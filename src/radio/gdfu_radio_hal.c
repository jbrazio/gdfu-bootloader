// SX1262 GFSK driver shared by the target (blocking wrappers) and the proxy
// (start/poll). MCU access goes through gdfu_radio_port.h.
#include "gdfu_radio_hal.h"
#include "gdfu_radio_port.h"
#include "gdfu_radio_profile.h"

#include <string.h>

#define SX1262_SET_STANDBY              0x80
#define SX1262_SET_TX                   0x83
#define SX1262_SET_RX                   0x82
#define SX1262_SET_RF_FREQUENCY         0x86
#define SX1262_CALIBRATE                0x89
#define SX1262_CALIBRATE_IMAGE          0x98
#define SX1262_SET_PACKET_TYPE          0x8A
#define SX1262_SET_TX_PARAMS            0x8E
#define SX1262_SET_MODULATION_PARAMS    0x8B
#define SX1262_SET_PACKET_PARAMS        0x8C
#define SX1262_SET_BUFFER_BASE_ADDRESS  0x8F
#define SX1262_SET_DIO_IRQ_PARAMS       0x08
#define SX1262_GET_IRQ_STATUS           0x12
#define SX1262_CLEAR_IRQ_STATUS         0x02
#define SX1262_SET_PA_CONFIG            0x95
#define SX1262_SET_DIO2_AS_RF_SWITCH    0x9D
#define SX1262_SET_DIO3_AS_TCXO         0x97
#define SX1262_WRITE_BUFFER             0x0E
#define SX1262_READ_BUFFER              0x1E
#define SX1262_WRITE_REGISTER           0x0D
#define SX1262_READ_REGISTER            0x1D
#define SX1262_GET_RX_BUFFER_STATUS     0x13
#define SX1262_GET_PACKET_STATUS        0x14
#define SX1262_SET_RX_TX_FALLBACK_MODE  0x93

#define SX1262_IRQ_TX_DONE              0x0001
#define SX1262_IRQ_RX_DONE              0x0002
#define SX1262_IRQ_CRC_ERR              0x0040
#define SX1262_IRQ_TIMEOUT              0x0200

// SetDIO3AsTcxoCtrl voltage code. A board whose TCXO does not run from 1.8 V
// defines its own in board.mk.
#ifndef SX1262_TCXO_VOLTAGE
#define SX1262_TCXO_VOLTAGE 0x02 // 1.8 V
#endif

static uint8_t s_profile = GDFU_PROFILE;
static uint8_t s_tx_power = GDFU_DEFAULT_TX_POWER_DBM;
static uint8_t s_rx_buf[258];

// STDBY_XOSC keeps the TCXO running, so RX and TX start within about 100 us.
// STDBY_RC stops it: the next SetTx then waits the 5 ms TCXO start-up, which
// is the reply delay a radio running older firmware needs (see tx_start_ex).
static uint8_t s_standby[2] = { SX1262_SET_STANDBY, 0x01 };
static uint8_t s_standby_rc[2] = { SX1262_SET_STANDBY, 0x00 };
static bool s_listening;     // continuous RX restarted after a received frame
static uint32_t s_rx_done_us; // when the last frame was read
static uint8_t s_clear_irq[3] = { SX1262_CLEAR_IRQ_STATUS, 0xFF, 0xFF };

static int set_packet_params(uint8_t payload_len)
{
  uint8_t pkt_params[10] = {
    SX1262_SET_PACKET_PARAMS,
    0x00, 0x20, // 32-bit preamble
    0x05,       // preamble detector 16 bits
    0x10,       // sync word 16 bits
    0x00,       // no address filtering
    0x01,       // variable length
    payload_len,
    0x02,       // CRC 2 bytes, non-inverted
    0x01,       // whitening off
  };
  return gdfu_port_cmd_write(pkt_params, sizeof(pkt_params));
}

int gdfu_radio_set_tx_power(uint8_t dbm)
{
  if (!gdfu_tx_power_valid(dbm)) return -1;
  // The requested power is the output power. A board whose front end has an
  // external PA declares its gain in SX1262_PA_TX_GAIN_DB (board.mk); the chip
  // is then driven lower by that gain. SetTxParams takes a signed byte, so
  // the result may be negative. Boards without the define are unchanged.
#ifdef SX1262_PA_TX_GAIN_DB
  int8_t const chip_dbm = (int8_t) dbm - (int8_t) SX1262_PA_TX_GAIN_DB;
#else
  int8_t const chip_dbm = (int8_t) dbm;
#endif
  const uint8_t tx_params[3] = { SX1262_SET_TX_PARAMS, (uint8_t) chip_dbm, 0x04 };
  if (gdfu_port_cmd_write(tx_params, sizeof(tx_params)) != 0) return -1;
  s_tx_power = dbm;
  return 0;
}

uint8_t gdfu_radio_profile(void)
{
  return s_profile;
}

int gdfu_radio_configure(uint8_t profile, uint8_t tx_power_dbm)
{
  if (!gdfu_profile_valid(profile) || !gdfu_tx_power_valid(tx_power_dbm)) return -1;
#if defined(GFSK_DFU_REPEATER) && GFSK_DFU_REPEATER
  // A repeater's band is fixed when it is built (the package name carries it). No frame and no
  // caller retunes it at runtime; only a new bootloader image changes the band. The companion
  // build follows the app's RADIO_CONFIG instead.
  if (profile != GDFU_PROFILE) return -1;
#endif
  if (gdfu_port_init() != 0) return -1;
  s_profile = profile;
  s_tx_power = tx_power_dbm;

  s_listening = false;
  if (gdfu_port_cmd_write(s_standby_rc, sizeof(s_standby_rc)) != 0) return -1;

  uint8_t tcxo[5] = { SX1262_SET_DIO3_AS_TCXO, SX1262_TCXO_VOLTAGE, 0x00, 0x01, 0x40 }; // 5 ms
  if (gdfu_port_cmd_write(tcxo, sizeof(tcxo)) != 0) return -1;
  uint8_t rfsw[2] = { SX1262_SET_DIO2_AS_RF_SWITCH, 0x01 };
  if (gdfu_port_cmd_write(rfsw, sizeof(rfsw)) != 0) return -1;

  uint8_t cal[2] = { SX1262_CALIBRATE, 0x7F };
  gdfu_port_cmd_write(cal, sizeof(cal));
  gdfu_port_delay_ms(5);

  gdfu_cal_image_t const band = gdfu_profile_cal_image(profile);
  uint8_t cimg[3] = { SX1262_CALIBRATE_IMAGE, band.lo, band.hi };
  gdfu_port_cmd_write(cimg, sizeof(cimg));
  gdfu_port_delay_ms(5);

  uint8_t pkt_type[2] = { SX1262_SET_PACKET_TYPE, 0x00 };
  if (gdfu_port_cmd_write(pkt_type, sizeof(pkt_type)) != 0) return -1;
  // After TX_DONE the chip falls back to STDBY_XOSC instead of STDBY_RC, so
  // the TCXO keeps running into the next RX.
  uint8_t fallback[2] = { SX1262_SET_RX_TX_FALLBACK_MODE, 0x30 };
  if (gdfu_port_cmd_write(fallback, sizeof(fallback)) != 0) return -1;

  uint32_t rf_freq = gdfu_profile_rf_reg(gdfu_profile_frequency_hz(profile));
  uint8_t freq_cmd[5] = {
    SX1262_SET_RF_FREQUENCY,
    (uint8_t)(rf_freq >> 24), (uint8_t)(rf_freq >> 16), (uint8_t)(rf_freq >> 8), (uint8_t) rf_freq,
  };
  if (gdfu_port_cmd_write(freq_cmd, sizeof(freq_cmd)) != 0) return -1;

  uint8_t pa[5] = { SX1262_SET_PA_CONFIG, 0x04, 0x07, 0x00, 0x01 };
  if (gdfu_port_cmd_write(pa, sizeof(pa)) != 0) return -1;
  if (gdfu_radio_set_tx_power(tx_power_dbm) != 0) return -1;

  uint32_t br = (32u * 32000000u) / GDFU_BITRATE_BPS;
  uint32_t fdev = ((uint64_t) GDFU_DEVIATION_HZ << 25) / 32000000u;
  uint8_t mod[9] = {
    SX1262_SET_MODULATION_PARAMS,
    (uint8_t)(br >> 16), (uint8_t)(br >> 8), (uint8_t) br,
    0x09,  // Gaussian BT 0.5
    0x12,  // rxBw = 187.2 kHz DSB (SX126X_GFSK_BW_187200), all profiles
    (uint8_t)(fdev >> 16), (uint8_t)(fdev >> 8), (uint8_t) fdev,
  };
  if (gdfu_port_cmd_write(mod, sizeof(mod)) != 0) return -1;
  if (set_packet_params(0xFF) != 0) return -1;

  uint8_t sync[6] = { SX1262_WRITE_REGISTER, 0x06, 0xC0, 0x13, 0x37, 0x00 };
  if (gdfu_port_cmd_write(sync, sizeof(sync)) != 0) return -1;

  // TX modulation workaround (Semtech errata for GFSK): set bit 2 of
  // SX126X_REG_SENSITIVITY_CONFIG (0x0889), else the TX signal is corrupt.
  {
    uint8_t rdcmd[3] = { SX1262_READ_REGISTER, 0x08, 0x89 };
    uint8_t rsp[2] = {0};
    gdfu_port_cmd_read(rdcmd, sizeof(rdcmd), rsp, sizeof(rsp));
    uint8_t wrcmd[4] = { SX1262_WRITE_REGISTER, 0x08, 0x89, (uint8_t)(rsp[1] | 0x04) };
    gdfu_port_cmd_write(wrcmd, sizeof(wrcmd));
  }
  // RX boosted gain: SX126X_REG_RXGAIN (0x08AC) = 0x96
  {
    uint8_t cmd[4] = { SX1262_WRITE_REGISTER, 0x08, 0xAC, 0x96 };
    gdfu_port_cmd_write(cmd, sizeof(cmd));
  }

  uint8_t base[3] = { SX1262_SET_BUFFER_BASE_ADDRESS, 0x00, 0x00 };
  if (gdfu_port_cmd_write(base, sizeof(base)) != 0) return -1;

  // IRQ mask and DIO1: TX_DONE | RX_DONE | CRC_ERR | TIMEOUT
  uint8_t irq[9] = { SX1262_SET_DIO_IRQ_PARAMS, 0x02, 0x43, 0x02, 0x43, 0x00, 0x00, 0x00, 0x00 };
  return gdfu_port_cmd_write(irq, sizeof(irq));
}

int gdfu_radio_tx_start_ex(const uint8_t *data, size_t length, bool fast)
{
  if (length == 0 || length > 255) return GDFU_RADIO_ERROR;

  s_listening = false;
  gdfu_port_cmd_write(fast ? s_standby : s_standby_rc, fast ? sizeof(s_standby) : sizeof(s_standby_rc));
  set_packet_params((uint8_t) length);
  gdfu_port_cmd_write(s_clear_irq, sizeof(s_clear_irq));

  uint8_t tx_buf[257];
  tx_buf[0] = SX1262_WRITE_BUFFER;
  tx_buf[1] = 0x00;
  memcpy(&tx_buf[2], data, length);
  if (gdfu_port_cmd_write(tx_buf, length + 2) != 0) return GDFU_RADIO_ERROR;

  if (fast)
  {
    // The peer arms its receiver after it sees its own TX_DONE; give it
    // GDFU_FAST_TURNAROUND_US from the end of the frame being answered.
    while ((uint32_t)(gdfu_port_micros() - s_rx_done_us) < GDFU_FAST_TURNAROUND_US) {}
  }
  gdfu_port_front_end_rx(false);
  uint8_t tx_cmd[4] = { SX1262_SET_TX, 0x00, 0x00, 0x00 };
  return gdfu_port_cmd_write(tx_cmd, sizeof(tx_cmd)) == 0 ? GDFU_RADIO_DONE : GDFU_RADIO_ERROR;
}

int gdfu_radio_tx_start(const uint8_t *data, size_t length)
{
  return gdfu_radio_tx_start_ex(data, length, false);
}

int gdfu_radio_tx_poll(void)
{
  if (!gdfu_port_dio1()) return GDFU_RADIO_PENDING;
  gdfu_port_cmd_write(s_clear_irq, sizeof(s_clear_irq));
  gdfu_port_cmd_write(s_standby, sizeof(s_standby));
  return GDFU_RADIO_DONE;
}

int gdfu_radio_rx_start(void)
{
  s_listening = false;
  gdfu_port_cmd_write(s_standby, sizeof(s_standby));
  set_packet_params(0xFF);
  gdfu_port_cmd_write(s_clear_irq, sizeof(s_clear_irq));
  gdfu_port_front_end_rx(true);
  uint8_t rx_cmd[4] = { SX1262_SET_RX, 0xFF, 0xFF, 0xFF }; // continuous
  return gdfu_port_cmd_write(rx_cmd, sizeof(rx_cmd)) == 0 ? GDFU_RADIO_DONE : GDFU_RADIO_ERROR;
}

static int rx_stop_error(void)
{
  s_listening = false;
  gdfu_port_cmd_write(s_standby, sizeof(s_standby));
  return GDFU_RADIO_ERROR;
}

// keep: listen again after the frame is read, so the next frame of a burst is
// caught even while the caller writes flash. RX is restarted for that: left
// running, the SX1262 often does not detect a frame that starts about 1 ms
// after the last one (issue #81).
static int rx_poll(uint8_t *data, size_t capacity, size_t *length, int8_t *rssi, bool keep)
{
  if (!gdfu_port_dio1()) return GDFU_RADIO_PENDING;

  uint8_t irq_cmd[1] = { SX1262_GET_IRQ_STATUS };
  uint8_t irq_rsp[3] = {0};
  if (gdfu_port_cmd_read(irq_cmd, sizeof(irq_cmd), irq_rsp, sizeof(irq_rsp)) != 0) return rx_stop_error();
  uint16_t irq = (uint16_t)((irq_rsp[1] << 8) | irq_rsp[2]);
  gdfu_port_cmd_write(s_clear_irq, sizeof(s_clear_irq));

  if ((irq & SX1262_IRQ_CRC_ERR) || !(irq & SX1262_IRQ_RX_DONE))
  {
    // Corrupt or foreign event: keep listening.
    return gdfu_radio_rx_start() == GDFU_RADIO_DONE ? GDFU_RADIO_PENDING : GDFU_RADIO_ERROR;
  }

  uint8_t rcmd[1] = { SX1262_GET_RX_BUFFER_STATUS };
  uint8_t rsp[3] = {0};
  if (gdfu_port_cmd_read(rcmd, sizeof(rcmd), rsp, sizeof(rsp)) != 0) return rx_stop_error();
  uint8_t plen = rsp[1];
  uint8_t offset = rsp[2];
  if (plen == 0 || plen > capacity) return rx_stop_error();

  uint8_t rbuf_cmd[2] = { SX1262_READ_BUFFER, offset };
  if (gdfu_port_cmd_read(rbuf_cmd, sizeof(rbuf_cmd), s_rx_buf, plen + 1) != 0) return rx_stop_error();
  s_rx_done_us = gdfu_port_micros();
  memcpy(data, &s_rx_buf[1], plen);
  *length = plen;

  if (rssi != NULL)
  {
    // GetPacketStatus (GFSK): [status][RxStatus][RssiSync][RssiAvg]; RssiSync = -dBm/2.
    uint8_t pcmd[1] = { SX1262_GET_PACKET_STATUS };
    uint8_t prsp[4] = {0};
    *rssi = gdfu_port_cmd_read(pcmd, sizeof(pcmd), prsp, sizeof(prsp)) == 0 ? (int8_t)(-(int)prsp[2] / 2) : 0;
  }
  s_listening = keep && gdfu_radio_rx_start() == GDFU_RADIO_DONE; // on failure the next receive starts it
  if (!keep) gdfu_port_cmd_write(s_standby, sizeof(s_standby));
  return GDFU_RADIO_DONE;
}

int gdfu_radio_rx_poll(uint8_t *data, size_t capacity, size_t *length, int8_t *rssi)
{
  return rx_poll(data, capacity, length, rssi, false);
}

bool gdfu_radio_rx_healthy(void)
{
  // RX gain, set by configure(). Not const: the SPI DMA cannot read flash.
  static uint8_t cmd[3] = { SX1262_READ_REGISTER, 0x08, 0xAC };
  uint8_t rsp[2];
  return gdfu_port_cmd_read(cmd, sizeof(cmd), rsp, sizeof(rsp)) == 0 &&
         (rsp[0] & 0x70) == 0x50 && rsp[1] == 0x96; // chip mode RX
}

// ---- Blocking wrappers (target) --------------------------------------------

int gdfu_radio_init(void)
{
  // Target: every (re)init returns to the default power; a session may have
  // raised it, and recover() must not carry that over.
  return gdfu_radio_configure(s_profile, GDFU_DEFAULT_TX_POWER_DBM);
}

// Blocking loops poll every GDFU_POLL_US so a frame is read, and the radio
// handed back, well inside the gap before the next frame of a burst.
#define GDFU_POLL_US 100u
#define GDFU_POLLS_PER_MS (1000u / GDFU_POLL_US)

int gdfu_radio_send_ex(const uint8_t *buf, size_t len, uint32_t timeout_ms, bool fast)
{
  if (gdfu_radio_tx_start_ex(buf, len, fast) != GDFU_RADIO_DONE) return -1;
  for (uint32_t polls = timeout_ms * GDFU_POLLS_PER_MS; polls > 0; --polls)
  {
    if (gdfu_radio_tx_poll() == GDFU_RADIO_DONE) return 0;
    gdfu_port_delay_us(GDFU_POLL_US);
  }
  gdfu_port_cmd_write(s_standby, sizeof(s_standby));
  return -1;
}

int gdfu_radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms)
{
  return gdfu_radio_send_ex(buf, len, timeout_ms, false);
}

int gdfu_radio_recv(uint8_t *buf, size_t cap, size_t *out_len, uint32_t timeout_ms)
{
  // Still listening since the last frame: a restart now, after the caller's
  // work, could cut off a frame already arriving.
  if (!s_listening && gdfu_radio_rx_start() != GDFU_RADIO_DONE) return -1;
  for (uint32_t polls = timeout_ms * GDFU_POLLS_PER_MS; polls > 0; --polls)
  {
    int r = rx_poll(buf, cap, out_len, NULL, true);
    if (r != GDFU_RADIO_PENDING) return r == GDFU_RADIO_DONE ? 0 : -1;
    gdfu_port_delay_us(GDFU_POLL_US);
  }
  // Keep listening: a stop here cuts off a frame that is arriving (issue #84).
  // The check only reads. If the radio is no longer in RX, or lost its
  // configuration in a chip reset (issue #87), configure it again with the
  // power of the session. The next receive starts it.
  s_listening = gdfu_radio_rx_healthy();
  if (!s_listening) (void) gdfu_radio_configure(s_profile, s_tx_power);
  return -1;
}

void gdfu_radio_recover(void)
{
  gdfu_radio_init();
}

void gdfu_radio_sleep(void)
{
  s_listening = false;
  gdfu_port_front_end_rx(false);
  gdfu_port_cmd_write(s_standby_rc, sizeof(s_standby_rc));
}
