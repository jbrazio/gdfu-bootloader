// AES and random numbers from the nRF52840 ECB and RNG peripherals. The
// SoftDevice owns both when it is enabled, so this file is for the repeater
// build only, which never enables it.
#include "gdfu_auth.h"

#include <string.h>

#include "nrf.h"

void gdfu_port_aes128(const uint8_t *key, const uint8_t *in, uint8_t *out)
{
  // ECB data structure, read and written by EasyDMA: key, clear text, cipher text.
  struct { uint8_t key[16], clear[16], cipher[16]; } volatile ecb;
  for (size_t i = 0; i < 16u; ++i)
  {
    ecb.key[i] = key[i];
    ecb.clear[i] = in[i];
  }
  NRF_ECB->ECBDATAPTR = (uint32_t)&ecb;
  NRF_ECB->EVENTS_ENDECB = 0u;
  NRF_ECB->TASKS_STARTECB = 1u;
  // Cannot abort: nothing here stops the ECB or uses the CCM and AAR, which share its AES core.
  while (NRF_ECB->EVENTS_ENDECB == 0u) {}
  for (size_t i = 0; i < 16u; ++i)
  {
    out[i] = ecb.cipher[i];
    ecb.key[i] = 0u; // leaves no session key on the stack
  }
}

void gdfu_port_random(uint8_t *out, size_t len)
{
  NRF_RNG->CONFIG = RNG_CONFIG_DERCEN_Msk; // bias correction
  NRF_RNG->EVENTS_VALRDY = 0u;
  NRF_RNG->TASKS_START = 1u;
  for (size_t i = 0; i < len; ++i)
  {
    while (NRF_RNG->EVENTS_VALRDY == 0u) {}
    NRF_RNG->EVENTS_VALRDY = 0u;
    out[i] = (uint8_t)NRF_RNG->VALUE;
  }
  NRF_RNG->TASKS_STOP = 1u;
}
