#include <assert.h>
#include <stdio.h>

#include "gdfu_radio_profile.h"

int main(void)
{
  // Profile table matches the compiled-in values the target has always used.
  assert(gdfu_profile_frequency_hz(1u) == 433175000u);
  assert(gdfu_profile_frequency_hz(2u) == 864100000u);
  assert(gdfu_profile_frequency_hz(3u) == 915000000u);
  assert(gdfu_profile_frequency_hz(0u) == 0u);
  assert(gdfu_profile_frequency_hz(4u) == 0u);
  assert(gdfu_profile_valid(1u) && gdfu_profile_valid(3u));
  assert(!gdfu_profile_valid(0u) && !gdfu_profile_valid(4u));

  // CalibrateImage bands per SX1262 datasheet table 9-2.
  gdfu_cal_image_t cal = gdfu_profile_cal_image(1u);
  assert(cal.lo == 0xD7 && cal.hi == 0xDB);
  cal = gdfu_profile_cal_image(2u);
  assert(cal.lo == 0xD7 && cal.hi == 0xD8);
  cal = gdfu_profile_cal_image(3u);
  assert(cal.lo == 0xE1 && cal.hi == 0xE9);

  // RF frequency register: freq * 2^25 / 32 MHz, no 32-bit overflow.
  assert(gdfu_profile_rf_reg(433175000u) == 454216908u);
  assert(gdfu_profile_rf_reg(915000000u) == 959447040u);

  assert(gdfu_tx_power_valid(10u) && gdfu_tx_power_valid(22u));
  assert(!gdfu_tx_power_valid(9u) && !gdfu_tx_power_valid(23u));
  puts("gdfu_radio_profile ok");
  return 0;
}
