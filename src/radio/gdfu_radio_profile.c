#include "gdfu_radio_profile.h"

static const uint32_t s_frequency_hz[] = {
  [GDFU_PROFILE_ID_433] = 433175000u,
  [GDFU_PROFILE_ID_868] = 864100000u,
  [GDFU_PROFILE_ID_915] = 915000000u,
};

bool gdfu_profile_valid(uint8_t profile)
{
  return profile >= GDFU_PROFILE_ID_433 && profile <= GDFU_PROFILE_ID_915;
}

uint32_t gdfu_profile_frequency_hz(uint8_t profile)
{
  return gdfu_profile_valid(profile) ? s_frequency_hz[profile] : 0u;
}

// SX1262 datasheet table 9-2. If a profile frequency changes, the calibration
// range must include the new frequency, here and in gdfu-proxy.
gdfu_cal_image_t gdfu_profile_cal_image(uint8_t profile)
{
  uint32_t const hz = gdfu_profile_frequency_hz(profile);
  if (hz > 900000000u) return (gdfu_cal_image_t){ 0xE1, 0xE9 }; // 902–928 MHz
  if (hz > 800000000u) return (gdfu_cal_image_t){ 0xD7, 0xDB }; // 863–870 MHz
  return (gdfu_cal_image_t){ 0x6B, 0x6F };                      // 430–440 MHz
}

uint32_t gdfu_profile_rf_reg(uint32_t frequency_hz)
{
  return (uint32_t)(((uint64_t)frequency_hz << 25) / 32000000ULL);
}

bool gdfu_tx_power_valid(uint8_t dbm)
{
  return dbm >= GDFU_MIN_TX_POWER_DBM && dbm <= GDFU_MAX_TX_POWER_DBM;
}
