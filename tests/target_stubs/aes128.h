// Host stand-in for the AES port function: a small software AES-128 (FIPS 197).
// Test use only: it is not constant-time.
#ifndef TEST_AES128_H
#define TEST_AES128_H
#include <stdint.h>
#include <string.h>

static uint8_t aes_xtime(uint8_t a) { return (uint8_t)((a << 1) ^ ((a >> 7) * 0x1Bu)); }

static uint8_t aes_sbox(uint8_t v)
{
  static uint8_t table[256];
  if (table[0] == 0u)
  {
    uint8_t p = 1u, q = 1u; // q is always the inverse of p
    do
    {
      p = (uint8_t)(p ^ aes_xtime(p));
      q ^= (uint8_t)(q << 1);
      q ^= (uint8_t)(q << 2);
      q ^= (uint8_t)(q << 4);
      if (q & 0x80u) q ^= 0x09u;
      uint8_t r = q;
      for (int s = 1; s <= 4; ++s) r ^= (uint8_t)((q << s) | (q >> (8 - s)));
      table[p] = r ^ 0x63u;
    } while (p != 1u);
    table[0] = 0x63u;
  }
  return table[v];
}

void gdfu_port_aes128(const uint8_t *key, const uint8_t *in, uint8_t *out)
{
  uint8_t k[16], s[16], t[16], rcon = 1u;
  memcpy(k, key, 16);
  for (int i = 0; i < 16; ++i) s[i] = in[i] ^ k[i];
  for (int round = 1; round <= 10; ++round)
  {
    for (int i = 0; i < 16; ++i) t[i] = aes_sbox(s[(i + 4 * (i % 4)) % 16]);
    for (int c = 0; c < 16; c += 4)
    {
      uint8_t const all = t[c] ^ t[c + 1] ^ t[c + 2] ^ t[c + 3];
      for (int r = 0; r < 4; ++r)
        s[c + r] = round == 10 ? t[c + r] : (uint8_t)(t[c + r] ^ all ^ aes_xtime(t[c + r] ^ t[c + (r + 1) % 4]));
    }
    for (int i = 0; i < 4; ++i) k[i] ^= aes_sbox(k[12 + (i + 1) % 4]);
    k[0] ^= rcon;
    rcon = aes_xtime(rcon);
    for (int i = 4; i < 16; ++i) k[i] ^= k[i - 4];
    for (int i = 0; i < 16; ++i) s[i] ^= k[i];
  }
  memcpy(out, s, 16);
}
#endif
