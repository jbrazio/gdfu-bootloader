#include "gdfu_auth.h"

#include <string.h>

#define BLOCK 16u

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

// Multiplies by x in GF(2^128), RFC 4493 section 2.3.
static void subkey_double(uint8_t *k)
{
  uint8_t const carry = (uint8_t)(k[0] >> 7);
  for (size_t i = 0; i < BLOCK - 1u; ++i) k[i] = (uint8_t)((k[i] << 1) | (k[i + 1u] >> 7));
  k[BLOCK - 1u] = (uint8_t)((k[BLOCK - 1u] << 1) ^ (carry * 0x87u));
}

void gdfu_auth_cmac(const uint8_t *key, const uint8_t *msg, size_t len, uint8_t *out)
{
  uint8_t subkey[BLOCK] = { 0 };
  uint8_t state[BLOCK] = { 0 };
  gdfu_port_aes128(key, subkey, subkey);
  subkey_double(subkey);

  while (len > BLOCK)
  {
    for (size_t i = 0; i < BLOCK; ++i) state[i] ^= msg[i];
    gdfu_port_aes128(key, state, state);
    msg += BLOCK;
    len -= BLOCK;
  }
  if (len < BLOCK)
  {
    subkey_double(subkey);
    state[len] ^= 0x80u;
  }
  for (size_t i = 0; i < len; ++i) state[i] ^= msg[i];
  for (size_t i = 0; i < BLOCK; ++i) state[i] ^= subkey[i];
  gdfu_port_aes128(key, state, out);
}

void gdfu_auth_fingerprint(const uint8_t *key, uint8_t *out)
{
  uint8_t const label = 0x03u;
  uint8_t mac[BLOCK];
  gdfu_auth_cmac(key, &label, 1u, mac);
  memcpy(out, mac, GDFU_AUTH_FINGERPRINT_LEN);
}

void gdfu_auth_select(const uint32_t *uicr, gdfu_auth_slot_t *out)
{
  memset(out, 0, sizeof(*out));
  for (uint8_t slot = 0; slot < GDFU_AUTH_SLOTS; ++slot, uicr += GDFU_AUTH_SLOT_WORDS)
  {
    uint32_t const commit = uicr[4];
    if (commit == 0xFFFFFFFFu) continue; // empty, or power was lost before the commit word
    if ((uicr[0] | uicr[1] | uicr[2] | uicr[3] | commit) == 0u) continue; // cleared

    uint8_t fingerprint[GDFU_AUTH_FINGERPRINT_LEN];
    gdfu_auth_fingerprint((const uint8_t *)uicr, fingerprint);
    if (memcmp(fingerprint, &commit, sizeof(fingerprint)) == 0)
    {
      // Slots go up, so the last valid one wins.
      out->state = GDFU_AUTH_ACTIVE;
      out->index = slot;
      memcpy(out->key, uicr, sizeof(out->key));
      memcpy(out->fingerprint, fingerprint, sizeof(out->fingerprint));
    }
    else if (out->state == GDFU_AUTH_NO_KEY)
    {
      out->state = GDFU_AUTH_LOCKED;
    }
  }
}

void gdfu_auth_derive(const uint8_t *key, const uint8_t *challenge, const uint8_t *nonce, uint32_t target_id,
                      gdfu_auth_keys_t *out)
{
  uint8_t msg[1u + GDFU_AUTH_CHALLENGE_LEN + GDFU_AUTH_NONCE_LEN + 4u];
  msg[0] = 0x01u;
  memcpy(&msg[1], challenge, GDFU_AUTH_CHALLENGE_LEN);
  memcpy(&msg[1u + GDFU_AUTH_CHALLENGE_LEN], nonce, GDFU_AUTH_NONCE_LEN);
  put_u32(&msg[1u + GDFU_AUTH_CHALLENGE_LEN + GDFU_AUTH_NONCE_LEN], target_id);
  gdfu_auth_cmac(key, msg, sizeof(msg), out->enc);
  msg[0] = 0x02u;
  gdfu_auth_cmac(key, msg, sizeof(msg), out->mac);
}

// len: at most GDFU_MAX_PAYLOAD; gdfu_auth_check() is the only caller and guards it.
static void auth_tag(const gdfu_auth_keys_t *keys, uint8_t type, uint32_t offset, const uint8_t *body, size_t len,
                     uint8_t *out)
{
  uint8_t msg[5u + GDFU_MAX_PAYLOAD];
  uint8_t mac[BLOCK];
  msg[0] = type;
  put_u32(&msg[1], offset);
  memcpy(&msg[5], body, len);
  gdfu_auth_cmac(keys->mac, msg, 5u + len, mac);
  memcpy(out, mac, GDFU_AUTH_TAG_LEN);
}

bool gdfu_auth_tag_equal(const uint8_t *a, const uint8_t *b)
{
  uint8_t volatile diff = 0u;
  for (size_t i = 0; i < GDFU_AUTH_TAG_LEN; ++i) diff |= (uint8_t)(a[i] ^ b[i]);
  return diff == 0u;
}

bool gdfu_auth_check(const gdfu_auth_keys_t *keys, uint8_t type, uint32_t offset, const uint8_t *payload, size_t len)
{
  if (len <= GDFU_AUTH_TAG_LEN || len > GDFU_MAX_PAYLOAD) return false;
  uint8_t tag[GDFU_AUTH_TAG_LEN];
  auth_tag(keys, type, offset, payload, len - GDFU_AUTH_TAG_LEN, tag);
  return gdfu_auth_tag_equal(tag, &payload[len - GDFU_AUTH_TAG_LEN]);
}

void gdfu_auth_crypt(const gdfu_auth_keys_t *keys, uint32_t offset, uint8_t *data, size_t len)
{
  if (len > GDFU_AUTH_MAX_PLAIN) return; // no caller does this: keeps the counter inside one payload
  uint8_t counter[BLOCK] = { 0 };
  uint8_t stream[BLOCK];
  put_u32(counter, offset);
  for (size_t i = 0; i < len; ++i)
  {
    if (i % BLOCK == 0u)
    {
      counter[BLOCK - 1u] = (uint8_t)(i / BLOCK);
      gdfu_port_aes128(keys->enc, counter, stream);
    }
    data[i] ^= stream[i % BLOCK];
  }
}

void gdfu_auth_wipe(gdfu_auth_keys_t *keys)
{
  // volatile: the compiler must not drop writes to a buffer nobody reads again.
  uint8_t volatile *p = (uint8_t volatile *)keys;
  for (size_t i = 0; i < sizeof(*keys); ++i) p[i] = 0u;
}
