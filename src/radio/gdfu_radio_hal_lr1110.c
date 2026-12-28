// LR1110 GFSK driver with the same API, on-air format and timing as the SX1262
// driver in gdfu_radio_hal.c. A board selects it with GDFU_RADIO_HAL in board.mk.
// Commands and constants follow Semtech SWDR001 (lr11xx_driver).
#include "gdfu_radio_hal.h"
#include "gdfu_radio_port.h"
#include "gdfu_radio_profile.h"

#include <string.h>

#define LR_IRQ_TX_DONE 0x00000004u
#define LR_IRQ_RX_DONE 0x00000008u
#define LR_IRQ_CRC_ERR 0x00000080u
#define LR_IRQ_TIMEOUT 0x00000400u
#define LR_IRQ_MASK (LR_IRQ_TX_DONE | LR_IRQ_RX_DONE | LR_IRQ_CRC_ERR | LR_IRQ_TIMEOUT)

#define U16(v) (uint8_t)((v) >> 8), (uint8_t)(v)
#define U32(v) (uint8_t)((v) >> 24), (uint8_t)((v) >> 16), (uint8_t)((v) >> 8), (uint8_t)(v)

// The SPI DMA reads RAM only, so commands are built on the stack.
#define CMD(...) cmd((uint8_t[]){ __VA_ARGS__ }, sizeof((uint8_t[]){ __VA_ARGS__ }))

static uint8_t s_profile = GDFU_PROFILE;
static uint8_t s_tx_power = GDFU_DEFAULT_TX_POWER_DBM;
static uint8_t s_rx_buf[256];
static bool s_listening;      // continuous RX restarted after a received frame
static uint32_t s_rx_done_us; // when the last frame was read

static int cmd(const uint8_t *bytes, size_t len)
{
  return gdfu_port_cmd_write(bytes, len);
}

// rsp[0] is Stat1. Command status 3 means that data follows; anything else is
// the default status stream, which must not be taken for the answer.
static int get(const uint8_t *request, uint16_t len, uint8_t *rsp, uint16_t rsp_len)
{
  for (int tries = 0; tries < 3; ++tries)
  {
    if (gdfu_port_cmd_read(request, len, rsp, rsp_len) != 0) return -1;
    if (((rsp[0] >> 1) & 0x03u) == 0x03u) return 0;
  }
  return -1;
}

// [Stat1][Stat2][IRQ:4], clocked out without a command.
static int read_status(uint8_t status[6])
{
  return gdfu_port_cmd_read(NULL, 0, status, 6);
}

// STDBY_XOSC keeps the TCXO running. STDBY_RC stops it, so the next SetTx waits
// for the 5 ms start-up that older peers need (see tx_start_ex).
static int standby(bool xosc)
{
  return CMD(0x01, 0x1C, xosc);
}

// Start-up holds BUSY high for about 270 ms and calibration for 33 ms, but a
// write waits only 10 ms. Repeat a harmless command until the chip accepts it.
static int wait_ready(void)
{
  for (int tries = 0; tries < 50; ++tries)
  {
    if (standby(false) == 0) return 0;
  }
  return -1;
}

static int clear_irq(void)
{
  return CMD(0x01, 0x14, 0xFF, 0xFF, 0xFF, 0xFF);
}

static int set_packet_params(uint8_t payload_len)
{
  return CMD(0x02, 0x10,
             0x00, GDFU_PREAMBLE_BITS,
             0x05,        // preamble detector 16 bits
             0x10,        // sync word 16 bits
             0x00,        // no address filtering
             0x01,        // variable length
             payload_len,
             0x02,        // CRC 2 bytes, non-inverted
             0x01);       // whitening on, as the SX1262 driver
}

// Semtech applies this register fix (high ACP) before every SetRx and SetTx.
static int high_acp_fix(void)
{
  return CMD(0x01, 0x0C, U32(0x00F30054u), U32(1u << 30), U32(0u));
}

int gdfu_radio_set_tx_power(uint8_t dbm)
{
  if (!gdfu_tx_power_valid(dbm)) return -1;
  if (CMD(0x02, 0x11, dbm, 0x0B) != 0) return -1; // ramp 192 us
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
  if (profile != GDFU_PROFILE) return -1; // the band is fixed when the image is built
#endif
  if (gdfu_port_init() != 0) return -1;
  s_profile = profile;
  s_tx_power = tx_power_dbm;
  s_listening = false;

  if (wait_ready() != 0) return -1;

  uint32_t const hz = gdfu_profile_frequency_hz(profile);
  gdfu_cal_image_t const band = gdfu_profile_cal_image(profile);
  int err = CMD(0x01, 0x10, 0x01);                   // DC/DC regulator
  // ponytail: T1000-E TCXO voltage and RF switch table; move them to board.h when a second LR1110 board comes.
  err |= CMD(0x01, 0x12, 0x0F, 0x00, 0x09, 0x0B, 0x0A, 0x00, 0x04, 0x00); // DIO5-8: enable, standby, RX, TX, TX HP, TX HF, GNSS, Wi-Fi
  err |= CMD(0x01, 0x17, 0x00, 0x00, 0x00, 0xA4);    // TCXO 1.6 V, 5 ms
  err |= CMD(0x01, 0x0F, 0x3F);                      // calibrate all blocks
  err |= wait_ready();
  err |= CMD(0x01, 0x0E);                            // clear the start-up errors
  err |= CMD(0x01, 0x11, band.lo, band.hi);
  err |= wait_ready();
  err |= CMD(0x02, 0x0E, 0x01);                      // GFSK
  err |= CMD(0x02, 0x13, 0x02);                      // STDBY_XOSC after TX
  err |= CMD(0x02, 0x0B, U32(hz));
  err |= CMD(0x02, 0x15, 0x01, 0x01, 0x04, 0x07);    // high power PA from VBAT, +22 dBm setting
  err |= gdfu_radio_set_tx_power(tx_power_dbm);
  err |= CMD(0x02, 0x0F, U32(GDFU_BITRATE_BPS), 0x09, 0x12, U32(GDFU_DEVIATION_HZ)); // BT 0.5, RX bandwidth 187.2 kHz
  err |= set_packet_params(0xFF);
  err |= CMD(0x02, 0x06, 0x13, 0x37, 0, 0, 0, 0, 0, 0);
  // The SX1262 driver uses these CRC and whitening values as chip defaults.
  err |= CMD(0x02, 0x24, U32(0x1D0Fu), U32(0x1021u));
  err |= CMD(0x02, 0x25, U16(0x0100u));
  err |= CMD(0x02, 0x27, 0x01);                      // boosted RX gain
  err |= CMD(0x01, 0x13, U32(LR_IRQ_MASK), U32(0u)); // IRQs on the DIO1 line
  err |= CMD(0x01, 0x00);                            // clear the reset flag that rx_healthy() reads
  return err != 0 ? -1 : 0;
}

int gdfu_radio_tx_start_ex(const uint8_t *data, size_t length, bool fast)
{
  if (length == 0 || length > 255) return GDFU_RADIO_ERROR;

  s_listening = false;
  standby(fast);
  set_packet_params((uint8_t) length);
  clear_irq();

  uint8_t tx_buf[257] = { 0x01, 0x09 };
  memcpy(&tx_buf[2], data, length);
  if (cmd(tx_buf, length + 2) != 0) return GDFU_RADIO_ERROR;
  high_acp_fix();

  if (fast)
  {
    // The peer arms its receiver after it sees its own TX_DONE.
    while ((uint32_t)(gdfu_port_micros() - s_rx_done_us) < GDFU_FAST_TURNAROUND_US) {}
  }
  return CMD(0x02, 0x0A, 0x00, 0x00, 0x00) == 0 ? GDFU_RADIO_DONE : GDFU_RADIO_ERROR;
}

int gdfu_radio_tx_start(const uint8_t *data, size_t length)
{
  return gdfu_radio_tx_start_ex(data, length, false);
}

int gdfu_radio_tx_poll(void)
{
  if (!gdfu_port_dio1()) return GDFU_RADIO_PENDING;
  clear_irq();
  standby(true);
  return GDFU_RADIO_DONE;
}

int gdfu_radio_rx_start(void)
{
  s_listening = false;
  standby(true);
  set_packet_params(0xFF);
  clear_irq();
  high_acp_fix();
  return CMD(0x02, 0x09, 0xFF, 0xFF, 0xFF) == 0 ? GDFU_RADIO_DONE : GDFU_RADIO_ERROR; // continuous
}

static int rx_stop_error(void)
{
  s_listening = false;
  standby(true);
  return GDFU_RADIO_ERROR;
}

// keep: listen again after the frame is read (issue #81, see gdfu_radio_hal.c).
static int rx_poll(uint8_t *data, size_t capacity, size_t *length, int8_t *rssi, bool keep)
{
  if (!gdfu_port_dio1()) return GDFU_RADIO_PENDING;

  uint8_t status[6];
  if (read_status(status) != 0) return rx_stop_error();
  uint8_t const irq = status[5]; // bits 0-7 hold RX_DONE and CRC_ERR
  clear_irq();

  if ((irq & LR_IRQ_CRC_ERR) || !(irq & LR_IRQ_RX_DONE))
  {
    // Corrupt or foreign event: keep listening.
    return gdfu_radio_rx_start() == GDFU_RADIO_DONE ? GDFU_RADIO_PENDING : GDFU_RADIO_ERROR;
  }

  uint8_t request[4] = { 0x02, 0x03 }; // GetRxBufferStatus
  uint8_t rsp[5];
  if (get(request, 2, rsp, 3) != 0) return rx_stop_error();
  uint8_t const plen = rsp[1];
  if (plen == 0 || plen > capacity) return rx_stop_error();

  request[0] = 0x01; // ReadBuffer8: offset, length
  request[1] = 0x0A;
  request[2] = rsp[2];
  request[3] = plen;
  if (get(request, 4, s_rx_buf, (uint16_t)(plen + 1u)) != 0) return rx_stop_error();
  s_rx_done_us = gdfu_port_micros();
  memcpy(data, &s_rx_buf[1], plen);
  *length = plen;

  if (rssi != NULL)
  {
    request[0] = 0x02; // GetPacketStatus: RssiSync = -dBm/2
    request[1] = 0x04;
    *rssi = get(request, 2, rsp, sizeof(rsp)) == 0 ? (int8_t)(-(int) rsp[1] / 2) : 0;
  }
  s_listening = keep && gdfu_radio_rx_start() == GDFU_RADIO_DONE; // on failure the next receive starts it
  if (!keep) standby(true);
  return GDFU_RADIO_DONE;
}

int gdfu_radio_rx_poll(uint8_t *data, size_t capacity, size_t *length, int8_t *rssi)
{
  return rx_poll(data, capacity, length, rssi, false);
}

bool gdfu_radio_rx_healthy(void)
{
  uint8_t status[6];
  // Stat2: [reset cause:4][chip mode:3][flash:1]. RX is mode 4. configure()
  // clears the reset cause, so any other value means the settings are lost.
  return read_status(status) == 0 && (status[1] & 0xFEu) == 0x08u;
}

// ---- Blocking wrappers (target), same behaviour as gdfu_radio_hal.c ---------

int gdfu_radio_init(void)
{
  return gdfu_radio_configure(s_profile, GDFU_DEFAULT_TX_POWER_DBM);
}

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
  standby(true);
  return -1;
}

int gdfu_radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms)
{
  return gdfu_radio_send_ex(buf, len, timeout_ms, false);
}

int gdfu_radio_recv(uint8_t *buf, size_t cap, size_t *out_len, uint32_t timeout_ms)
{
  if (!s_listening && gdfu_radio_rx_start() != GDFU_RADIO_DONE) return -1;
  for (uint32_t polls = timeout_ms * GDFU_POLLS_PER_MS; polls > 0; --polls)
  {
    int r = rx_poll(buf, cap, out_len, NULL, true);
    if (r != GDFU_RADIO_PENDING) return r == GDFU_RADIO_DONE ? 0 : -1;
    gdfu_port_delay_us(GDFU_POLL_US);
  }
  // Keep listening across the window (issue #84); configure again only if the
  // radio stopped or lost its settings (issue #87).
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
  standby(false);
}
