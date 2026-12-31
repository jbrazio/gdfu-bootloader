// Host test for the repeater build of the SX1262 HAL (GFSK_DFU_REPEATER=1): the band is fixed at
// build time and the TX power never drops below the floor, whatever a caller or a frame asks for.
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gdfu_config.h"
#include "gdfu_radio_hal.h"
#include "gdfu_radio_port.h"

#define SX_SET_TX_PARAMS 0x8E
#define SX_SET_RF_FREQUENCY 0x86

static uint8_t s_log[64][8];
static size_t s_log_count;

int gdfu_port_init(void) { return 0; }
void gdfu_port_delay_ms(uint32_t ms) { (void) ms; }
void gdfu_port_delay_us(uint32_t us) { (void) us; }
uint32_t gdfu_port_micros(void)
{
    static uint32_t us;
    return us += 100u;
}
bool gdfu_port_dio1(void) { return false; }
void gdfu_port_front_end_rx(bool on) { (void) on; }

int gdfu_port_cmd_write(const uint8_t *cmd, size_t len)
{
  assert(s_log_count < 64);
  memcpy(s_log[s_log_count], cmd, len < 8 ? len : 8);
  s_log_count++;
  return 0;
}

int gdfu_port_cmd_read(const uint8_t *wbuf, uint16_t wlen, uint8_t *rbuf, uint16_t rlen)
{
  (void) wbuf; (void) wlen;
  memset(rbuf, 0, rlen);
  return 0;
}

static int count_cmd(uint8_t opcode)
{
  int n = 0;
  for (size_t i = 0; i < s_log_count; ++i) if (s_log[i][0] == opcode) n++;
  return n;
}

static const uint8_t *last_cmd(uint8_t opcode)
{
  for (size_t i = s_log_count; i > 0; --i) if (s_log[i - 1][0] == opcode) return s_log[i - 1];
  return NULL;
}

int main(void)
{
  assert(GDFU_PROFILE == 2u); // compiled with -DGDFU_PROFILE=2 to prove it is not the default

  // Another band is refused before the radio is touched; the build's band is accepted.
  for (uint8_t profile = 1u; profile <= 3u; ++profile)
  {
    s_log_count = 0;
    int const res = gdfu_radio_configure(profile, GDFU_DEFAULT_TX_POWER_DBM);
    if (profile == GDFU_PROFILE)
    {
      assert(res == 0 && gdfu_radio_profile() == GDFU_PROFILE);
      assert(count_cmd(SX_SET_RF_FREQUENCY) == 1);
    }
    else
    {
      assert(res == -1 && gdfu_radio_profile() == GDFU_PROFILE);
      assert(s_log_count == 0);
    }
  }

  // Power floor: below GDFU_MIN_TX_POWER_DBM nothing reaches the radio, and the floor is 10 dBm.
  assert(GDFU_MIN_TX_POWER_DBM == 10u && GDFU_DEFAULT_TX_POWER_DBM >= GDFU_MIN_TX_POWER_DBM);
  s_log_count = 0;
  assert(gdfu_radio_set_tx_power(GDFU_MIN_TX_POWER_DBM - 1u) == -1);
  assert(gdfu_radio_set_tx_power(0u) == -1);
  assert(count_cmd(SX_SET_TX_PARAMS) == 0);
  assert(gdfu_radio_configure(GDFU_PROFILE, GDFU_MIN_TX_POWER_DBM - 1u) == -1);
  assert(count_cmd(SX_SET_TX_PARAMS) == 0);
  assert(gdfu_radio_set_tx_power(GDFU_MIN_TX_POWER_DBM) == 0);
  const uint8_t *txp = last_cmd(SX_SET_TX_PARAMS);
  assert(txp != NULL && txp[1] == GDFU_MIN_TX_POWER_DBM);
  assert(gdfu_radio_set_tx_power(GDFU_MAX_TX_POWER_DBM + 1u) == -1);

  // Recover keeps the fixed band and returns to the default power.
  assert(gdfu_radio_set_tx_power(GDFU_MAX_TX_POWER_DBM) == 0);
  s_log_count = 0;
  gdfu_radio_recover();
  assert(gdfu_radio_profile() == GDFU_PROFILE);
  txp = last_cmd(SX_SET_TX_PARAMS);
  assert(txp != NULL && txp[1] == GDFU_DEFAULT_TX_POWER_DBM);

  puts("gdfu_radio_hal repeater build: fixed band and 10 dBm floor OK");
  return 0;
}
