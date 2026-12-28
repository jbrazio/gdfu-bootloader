// Host test for the LR1110 HAL against a scripted fake port (no SPI, no delays).
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gdfu_radio_hal.h"
#include "gdfu_radio_port.h"

#define LR_CLEAR_IRQ 0x0114
#define LR_SET_STANDBY 0x011C
#define LR_SET_RX 0x0209
#define LR_SET_TX 0x020A
#define LR_SET_RF_FREQUENCY 0x020B
#define LR_SET_TX_PARAMS 0x0211

static uint8_t s_log[128][16];
static size_t s_log_count;
static bool s_dio1;
static uint8_t s_irq, s_stat2 = 0x09; // RX, flash, no reset cause
static uint8_t s_rx_len;
static int s_busy_writes; // writes that fail while the chip starts
static int s_stale_reads; // reads that return the status stream, not the answer
static uint32_t s_us;

int gdfu_port_init(void) { return 0; }
void gdfu_port_delay_ms(uint32_t ms) { s_us += ms * 1000u; }
void gdfu_port_delay_us(uint32_t us) { s_us += us; }
uint32_t gdfu_port_micros(void) { return s_us += 100u; }
bool gdfu_port_dio1(void) { return s_dio1; }
void gdfu_port_front_end_rx(bool on) { (void) on; }

int gdfu_port_cmd_write(const uint8_t *cmd, size_t len)
{
  if (s_busy_writes > 0) { --s_busy_writes; return -1; }
  assert(s_log_count < 128);
  memset(s_log[s_log_count], 0, 16);
  memcpy(s_log[s_log_count++], cmd, len < 16 ? len : 16);
  if (cmd[0] == 0x01 && cmd[1] == 0x0F) s_busy_writes = 5; // calibration holds BUSY for 33 ms on hardware
  return 0;
}

int gdfu_port_cmd_read(const uint8_t *wbuf, uint16_t wlen, uint8_t *rbuf, uint16_t rlen)
{
  memset(rbuf, 0, rlen);
  if (wlen == 0)
  {
    assert(rlen == 6);
    rbuf[0] = 0x04;
    rbuf[1] = s_stat2;
    rbuf[5] = s_irq;
    return 0;
  }
  if (s_stale_reads > 0) { --s_stale_reads; memset(rbuf, 0x04, rlen); return 0; }
  rbuf[0] = 0x06; // CMD_DATA
  switch ((wbuf[0] << 8) | wbuf[1])
  {
    case 0x0203: rbuf[1] = s_rx_len; rbuf[2] = 7; break;
    case 0x010A: assert(wbuf[2] == 7 && wbuf[3] == s_rx_len && rlen == s_rx_len + 1); memcpy(&rbuf[1], "GDFU!", 5); break;
    case 0x0204: rbuf[1] = 0xA0; break;
    default: assert(!"unexpected read");
  }
  return 0;
}

static int count(uint16_t op)
{
  int n = 0;
  for (size_t i = 0; i < s_log_count; ++i) n += ((s_log[i][0] << 8) | s_log[i][1]) == op;
  return n;
}

static const uint8_t *last(uint16_t op)
{
  for (size_t i = s_log_count; i > 0; --i) if (((s_log[i - 1][0] << 8) | s_log[i - 1][1]) == op) return s_log[i - 1];
  assert(!"command not sent");
  return NULL;
}

int main(void)
{
  // 433 MHz, unknown profiles and invalid power are refused before the radio is touched.
  assert(gdfu_radio_configure(1u, 10u) == -1);
  assert(gdfu_radio_configure(4u, 10u) == -1);
  assert(gdfu_radio_configure(2u, 9u) == -1);
  assert(gdfu_radio_configure(2u, 23u) == -1);
  assert(s_log_count == 0);
  assert(gdfu_radio_profile() == 2u); // default band of the board

  // BUSY stays high while the chip starts; a chip that never answers is an error.
  s_busy_writes = 30;
  assert(gdfu_radio_configure(3u, 10u) == 0);
  s_busy_writes = 1000;
  assert(gdfu_radio_configure(3u, 10u) == -1);
  s_busy_writes = 0;
  s_log_count = 0;
  assert(gdfu_radio_configure(3u, 10u) == 0);

  // Frequency in Hz, and the on-air format of the SX1262 driver.
  assert(memcmp(last(LR_SET_RF_FREQUENCY), "\x02\x0B\x36\x89\xCA\xC0", 6) == 0);
  assert(memcmp(last(0x020F), "\x02\x0F\x00\x01\x38\x80\x09\x12\x00\x00\x6D\x60", 12) == 0);
  assert(memcmp(last(0x0210), "\x02\x10\x00\x20\x05\x10\x00\x01\xFF\x02\x01", 11) == 0);
  assert(memcmp(last(0x0206), "\x02\x06\x13\x37\0\0\0\0\0\0", 10) == 0);
  assert(memcmp(last(0x0224), "\x02\x24\0\0\x1D\x0F\0\0\x10\x21", 10) == 0);
  assert(memcmp(last(0x0225), "\x02\x25\x01\x00", 4) == 0);
  assert(memcmp(last(0x0111), "\x01\x11\xE1\xE9", 4) == 0);

  // Recover returns to the default power.
  assert(gdfu_radio_set_tx_power(22u) == 0 && last(LR_SET_TX_PARAMS)[2] == 22u);
  gdfu_radio_recover();
  assert(last(LR_SET_TX_PARAMS)[2] == GDFU_DEFAULT_TX_POWER_DBM);

  // TX: old timing restarts the TCXO, the fast link waits for the turnaround.
  uint8_t frame[256] = { 0x47 }, buf[255];
  size_t len = 0;
  int8_t rssi = 0;
  assert(gdfu_radio_tx_start(frame, 256u) == GDFU_RADIO_ERROR);
  s_log_count = 0;
  assert(gdfu_radio_tx_start(frame, 71u) == 0);
  assert(last(LR_SET_STANDBY)[2] == 0 && count(LR_SET_TX) == 1 && last(0x0210)[8] == 71u);
  assert(gdfu_radio_tx_poll() == GDFU_RADIO_PENDING);
  s_dio1 = true;
  assert(gdfu_radio_tx_poll() == GDFU_RADIO_DONE);

  // RX: a CRC error keeps the radio listening.
  s_irq = 0x88;
  s_log_count = 0;
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == GDFU_RADIO_PENDING);
  assert(count(LR_SET_RX) == 1);

  // Good frame, also when the first read returns the status stream.
  s_irq = 0x08;
  s_rx_len = 5;
  s_stale_reads = 1;
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == GDFU_RADIO_DONE);
  assert(len == 5 && memcmp(buf, "GDFU!", 5) == 0 && rssi == -80);
  uint32_t const rx_done = s_us;
  s_log_count = 0;
  assert(gdfu_radio_tx_start_ex(frame, 71u, true) == 0);
  assert(last(LR_SET_STANDBY)[2] == 1);
  assert(s_us - rx_done >= GDFU_FAST_TURNAROUND_US && s_us - rx_done < GDFU_FAST_TURNAROUND_US + 1000u);
  s_stale_reads = 3;
  assert(gdfu_radio_rx_poll(buf, sizeof(buf), &len, &rssi) == GDFU_RADIO_ERROR);
  s_rx_len = 200;
  assert(gdfu_radio_rx_poll(buf, 100u, &len, &rssi) == GDFU_RADIO_ERROR);
  s_rx_len = 5;

  // Blocking receive: RX restarts after a frame (issue #81), and the end of a
  // window does not touch a healthy receiver (issue #84).
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == 0);
  assert(((s_log[s_log_count - 1][0] << 8) | s_log[s_log_count - 1][1]) == LR_SET_RX);
  s_dio1 = false;
  s_log_count = 0;
  assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1 && s_log_count == 0);

  // Standby or a chip reset: configure again with the session power (issue #87).
  assert(gdfu_radio_set_tx_power(22u) == 0);
  static const uint8_t fault[] = { 0x03, 0x29 }; // STDBY_RC; RX with a reset cause
  for (size_t i = 0; i < sizeof(fault); ++i)
  {
    s_stat2 = fault[i];
    s_log_count = 0;
    assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1);
    assert(count(LR_SET_RF_FREQUENCY) == 1 && last(LR_SET_TX_PARAMS)[2] == 22u);
    s_stat2 = 0x09;
    assert(gdfu_radio_recv(buf, sizeof(buf), &len, 1u) == -1 && count(LR_SET_RX) == 1);
  }

  puts("gdfu_radio_hal_lr1110 ok");
  return 0;
}
