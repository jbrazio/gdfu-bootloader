// Host test for the SX1262 HAL against a scripted fake port (no SPI, no delays).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gdfu_radio_hal.h"
#include "gdfu_radio_port.h"

#define SX_SET_STANDBY 0x80
#define SX_SET_TX 0x83
#define SX_SET_RX 0x82
#define SX_SET_RF_FREQUENCY 0x86
#define SX_CALIBRATE_IMAGE 0x98
#define SX_GET_IRQ_STATUS 0x12
#define SX_GET_RX_BUFFER_STATUS 0x13
#define SX_GET_PACKET_STATUS 0x14
#define SX_READ_BUFFER 0x1E
#define SX_READ_REGISTER 0x1D
#define SX_SET_DIO2_AS_RF_SWITCH 0x9D
#define SX_SET_DIO3_AS_TCXO 0x97
#define SX_SET_TX_PARAMS 0x8E
#define SX_SET_FALLBACK 0x93

static uint8_t s_log[64][8];
static size_t s_log_len[64];
static size_t s_log_count;
static bool s_dio1;
static uint16_t s_irq;
static uint8_t s_rx_len;
static uint8_t s_rssi_sync;
static uint8_t s_payload[255];
static uint8_t s_status, s_rx_gain; // status byte, RX gain register 0x08AC
static int s_read_rc;
static uint8_t s_fail_write; // opcode whose write fails, 0 = none

int gdfu_port_init(void) { return 0; }
static uint32_t s_us; // fake clock: every read advances it 100 us
void gdfu_port_delay_ms(uint32_t ms) { s_us += ms * 1000u; }
void gdfu_port_delay_us(uint32_t us) { s_us += us; }
uint32_t gdfu_port_micros(void) { return s_us += 100u; }
bool gdfu_port_dio1(void) { return s_dio1; }
void gdfu_port_front_end_rx(bool on) { (void) on; }

int gdfu_port_cmd_write(const uint8_t *cmd, size_t len)
{
  assert(s_log_count < 64);
  memcpy(s_log[s_log_count], cmd, len < 8 ? len : 8);
  s_log_len[s_log_count++] = len;
  return s_fail_write != 0u && cmd[0] == s_fail_write ? -1 : 0;
}

int gdfu_port_cmd_read(const uint8_t *wbuf, uint16_t wlen, uint8_t *rbuf, uint16_t rlen)
{
  (void) wlen;
  if (s_read_rc != 0) return s_read_rc;
  memset(rbuf, 0, rlen);
  rbuf[0] = s_status;
  switch (wbuf[0])
  {
    case SX_GET_IRQ_STATUS: rbuf[1] = (uint8_t)(s_irq >> 8); rbuf[2] = (uint8_t) s_irq; break;
    case SX_GET_RX_BUFFER_STATUS: rbuf[1] = s_rx_len; rbuf[2] = 0; break;
    case SX_GET_PACKET_STATUS: rbuf[2] = s_rssi_sync; break;
    case SX_READ_BUFFER: memcpy(&rbuf[1], s_payload, rlen - 1); break;
    case SX_READ_REGISTER: if (wbuf[1] == 0x08 && wbuf[2] == 0xAC) rbuf[1] = s_rx_gain; break;
    default: break;
  }
  return 0;
}

static int count_cmd(uint8_t opcode)
{
  int n = 0;
  for (size_t i = 0; i < s_log_count; ++i) if (s_log[i][0] == opcode) n++;
  return n;
}

static const uint8_t *find_cmd(uint8_t opcode)
{
  for (size_t i = s_log_count; i > 0; --i) if (s_log[i - 1][0] == opcode) return s_log[i - 1];
  return NULL;
}

static void reset_log(void) { s_log_count = 0; }

static const uint8_t *first_cmd(uint8_t opcode)
{
  for (size_t i = 0; i < s_log_count; ++i) if (s_log[i][0] == opcode) return s_log[i];
  return NULL;
}

// Byte the HAL must send to SetTxParams for a requested output power: the
// requested value, minus the board's external PA gain when one is declared.
static uint8_t chip_dbm(uint8_t dbm)
{
#ifdef SX1262_PA_TX_GAIN_DB
  return (uint8_t) ((int8_t) dbm - (int8_t) SX1262_PA_TX_GAIN_DB);
#else
  return dbm;
#endif
}

int main(void)
{
  // Invalid configuration touches no hardware.
  assert(gdfu_radio_configure(0u, 10u) == -1);
  assert(gdfu_radio_configure(4u, 10u) == -1);
  assert(gdfu_radio_configure(1u, 9u) == -1);
  assert(gdfu_radio_configure(1u, 23u) == -1);
  assert(s_log_count == 0);

  // Profile 3 programs the 915 MHz register value and the 902–928 MHz calibration band.
  assert(gdfu_radio_configure(3u, 10u) == 0);
  const uint8_t *freq = find_cmd(SX_SET_RF_FREQUENCY);
  assert(freq != NULL);
  uint32_t reg = ((uint32_t) freq[1] << 24) | ((uint32_t) freq[2] << 16) | ((uint32_t) freq[3] << 8) | freq[4];
  assert(reg == 959447040u);
  const uint8_t *cal = find_cmd(SX_CALIBRATE_IMAGE);
  assert(cal != NULL && cal[1] == 0xE1 && cal[2] == 0xE9);
  assert(gdfu_radio_profile() == 3u);
  // TCXO on DIO3 and RF switch on DIO2 are mandatory on every init.
  assert(count_cmd(SX_SET_DIO3_AS_TCXO) == 1 && count_cmd(SX_SET_DIO2_AS_RF_SWITCH) == 1);
  const uint8_t *tcxo = find_cmd(SX_SET_DIO3_AS_TCXO);
#ifdef SX1262_TCXO_VOLTAGE
  assert(tcxo != NULL && tcxo[1] == SX1262_TCXO_VOLTAGE);
#else
  assert(tcxo != NULL && tcxo[1] == 0x02); // 1.8 V
#endif
  // After TX the chip falls back to STDBY_XOSC, so the TCXO keeps running.
  const uint8_t *fb = find_cmd(SX_SET_FALLBACK);
  assert(fb != NULL && fb[1] == 0x30);

  // Target re-init (recover) always returns to the default power, not a
  // session-raised one.
  assert(gdfu_radio_set_tx_power(22u) == 0);
  const uint8_t *setp = find_cmd(SX_SET_TX_PARAMS);
  assert(setp != NULL && setp[1] == chip_dbm(22u));
  reset_log();
  gdfu_radio_recover();
  const uint8_t *txp = find_cmd(SX_SET_TX_PARAMS);
  assert(txp != NULL && txp[1] == chip_dbm(GDFU_DEFAULT_TX_POWER_DBM));

  // TX: too long is rejected; otherwise pending until DIO1, then standby.
  uint8_t frame[256];
  memset(frame, 0x47, sizeof(frame));
  assert(gdfu_radio_tx_start(frame, 256u) == -1);
  reset_log();
  s_dio1 = false;
  assert(gdfu_radio_tx_start(frame, 71u) == 0);
  assert(count_cmd(SX_SET_TX) == 1);
  assert(gdfu_radio_tx_poll() == 1);
  s_dio1 = true;
  reset_log();
  assert(gdfu_radio_tx_poll() == 0);
  assert(count_cmd(SX_SET_STANDBY) == 1);

  // RX: CRC-failed frames are dropped and the radio stays listening.
  reset_log();
  s_dio1 = false;
  assert(gdfu_radio_rx_start() == 0);
  assert(count_cmd(SX_SET_RX) == 1);
  uint8_t buf[255];
  size_t len = 0;
  int8_t rssi = 0;
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == 1);
  s_dio1 = true;
  s_irq = 0x0042; // RX_DONE | CRC_ERR
  reset_log();
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == 1);
  assert(count_cmd(SX_SET_RX) == 1);

  // Good frame: payload and RSSI (RssiSync 0xA0 → -80 dBm).
  s_irq = 0x0002;
  s_rx_len = 5;
  s_rssi_sync = 0xA0;
  memcpy(s_payload, "GDFU!", 5);
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == 0);
  assert(len == 5 && memcmp(buf, "GDFU!", 5) == 0);
  assert(rssi == -80);

  // Oversized frame for the caller's buffer is an error, not an overflow.
  s_rx_len = 200;
  assert(gdfu_radio_rx_poll(buf, 100u, &len, &rssi) == -1);

  // Old timing: STDBY_RC before SetTx, so the TCXO restarts (5 ms) first.
  s_dio1 = false;
  reset_log();
  assert(gdfu_radio_tx_start(frame, 71u) == 0);
  const uint8_t *sb = first_cmd(SX_SET_STANDBY);
  assert(sb != NULL && sb[1] == 0x00);

  // Fast: STDBY_XOSC, and SetTx no sooner than GDFU_FAST_TURNAROUND_US after
  // the last frame read.
  s_irq = 0x0002;
  s_rx_len = 5;
  s_dio1 = true;
  assert(gdfu_radio_rx_start() == 0);
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == 0);
  uint32_t const rx_done = s_us;
  s_dio1 = false;
  reset_log();
  assert(gdfu_radio_tx_start_ex(frame, 71u, true) == 0);
  sb = first_cmd(SX_SET_STANDBY);
  assert(sb != NULL && sb[1] == 0x01);
  assert(s_us - rx_done >= GDFU_FAST_TURNAROUND_US);
  assert(s_us - rx_done < GDFU_FAST_TURNAROUND_US + 1000u);

  // Issue #81: blocking receive restarts RX as soon as it has read a frame, so
  // the next frame of a burst is detected. The restart is the last command.
  s_dio1 = true;
  reset_log();
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 10u) == 0);
  assert(count_cmd(SX_SET_RX) == 2); // start, then restart after the frame
  assert(s_log[s_log_count - 1][0] == SX_SET_RX);
  // The next receive continues that RX: a restart at its start could cut off a
  // frame that is already arriving.
  s_dio1 = false;
  s_status = 0xD2; // RX
  s_rx_gain = 0x96;
  reset_log();
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1);
  assert(s_log_count == 0);
  // Issue #84: the end of a receive window does not touch the receiver either,
  // so a frame that arrives across it is read by the next receive.
  s_dio1 = true;
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 10u) == 0);
  assert(len == 5 && memcmp(buf, "GDFU!", 5) == 0);
  assert(count_cmd(SX_SET_RX) == 1 && s_log[s_log_count - 1][0] == SX_SET_RX); // only after the frame
  // A radio that stopped (standby), lost its configuration (chip reset), or does
  // not answer is found at the end of the window. It is configured again there
  // with the TX power of the session (issue #87), and the next receive starts it.
  assert(gdfu_radio_set_tx_power(22u) == 0);
  static const struct { uint8_t status, gain; int read_rc; } fault[] = {
    { 0xA2, 0x96, 0 }, { 0xD2, 0x94, 0 }, { 0xD2, 0x96, -1 },
  };
  s_dio1 = false;
  for (size_t i = 0; i < sizeof(fault) / sizeof(fault[0]); ++i)
  {
    s_status = fault[i].status;
    s_rx_gain = fault[i].gain;
    s_read_rc = fault[i].read_rc;
    reset_log();
    assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1);
    assert(count_cmd(SX_SET_RF_FREQUENCY) == 1 && count_cmd(SX_SET_DIO3_AS_TCXO) == 1);
    txp = find_cmd(SX_SET_TX_PARAMS);
    assert(txp != NULL && txp[1] == chip_dbm(22u));
    s_status = 0xD2;
    s_rx_gain = 0x96;
    s_read_rc = 0;
    reset_log();
    assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1);
    assert(count_cmd(SX_SET_RX) == 1);
    reset_log();
    assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1);
    assert(s_log_count == 0); // healthy again: it keeps listening
  }
  // A restart that fails does not lose the frame; the next receive starts RX.
  s_dio1 = true;
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 10u) == 0);
  memset(buf, 0, sizeof(buf));
  s_fail_write = SX_SET_RX;
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 10u) == 0);
  assert(len == 5 && memcmp(buf, "GDFU!", 5) == 0);
  s_fail_write = 0;
  s_dio1 = false;
  reset_log();
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1);
  assert(count_cmd(SX_SET_RX) == 1);
  // Start/poll callers (the proxy) get one frame and a stopped receiver.
  assert(gdfu_radio_rx_start() == 0);
  s_dio1 = true;
  reset_log();
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == 0);
  assert(count_cmd(SX_SET_RX) == 0 && count_cmd(SX_SET_STANDBY) == 1);

  // Health check: RX mode (0x5) and the configured gain, read without a write.
  reset_log();
  s_status = 0xD2;
  s_rx_gain = 0x96;
  assert(gdfu_radio_rx_healthy());
  s_status = 0xA2; // STBY_RC
  assert(!gdfu_radio_rx_healthy());
  s_status = 0xD2;
  s_rx_gain = 0x94; // reset value: listening, but with the configuration lost
  assert(!gdfu_radio_rx_healthy());
  s_rx_gain = 0x96;
  s_read_rc = -1; // BUSY stuck high
  assert(!gdfu_radio_rx_healthy());
  s_read_rc = 0;
  assert(s_log_count == 0);

  // Sleep turns the TCXO off.
  reset_log();
  gdfu_radio_sleep();
  sb = find_cmd(SX_SET_STANDBY);
  assert(sb != NULL && sb[1] == 0x00);

  puts("gdfu_radio_hal ok");
  return 0;
}
