// Host test for the authenticated transfer cryptography: FIPS 197, RFC 4493
// and the shared `auth` vectors.
#undef NDEBUG
#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "gdfu_auth.h"
#include "gdfu_config.h"
#include "gdfu_frame.h"
#include "gdfu_test_vectors.h"
#include "target_stubs/aes128.h"

static void test_aes_stub(void)
{
  // FIPS 197 C.1: key 00..0F is also the vector key.
  static const uint8_t expected[16] = { 0x69, 0xC4, 0xE0, 0xD8, 0x6A, 0x7B, 0x04, 0x30, 0xD8, 0xCD, 0xB7, 0x80, 0x70, 0xB4, 0xC5, 0x5A };
  uint8_t block[16];
  for (int i = 0; i < 16; ++i) block[i] = (uint8_t)(i * 0x11);
  gdfu_port_aes128(auth_vector_key, block, block);
  assert(memcmp(block, expected, 16) == 0);
}

static void test_cmac_rfc4493(void)
{
  static const uint8_t key[16] = { 0x2B, 0x7E, 0x15, 0x16, 0x28, 0xAE, 0xD2, 0xA6, 0xAB, 0xF7, 0x15, 0x88, 0x09, 0xCF, 0x4F, 0x3C };
  static const uint8_t msg[64] = {
    0x6B, 0xC1, 0xBE, 0xE2, 0x2E, 0x40, 0x9F, 0x96, 0xE9, 0x3D, 0x7E, 0x11, 0x73, 0x93, 0x17, 0x2A,
    0xAE, 0x2D, 0x8A, 0x57, 0x1E, 0x03, 0xAC, 0x9C, 0x9E, 0xB7, 0x6F, 0xAC, 0x45, 0xAF, 0x8E, 0x51,
    0x30, 0xC8, 0x1C, 0x46, 0xA3, 0x5C, 0xE4, 0x11, 0xE5, 0xFB, 0xC1, 0x19, 0x1A, 0x0A, 0x52, 0xEF,
    0xF6, 0x9F, 0x24, 0x45, 0xDF, 0x4F, 0x9B, 0x17, 0xAD, 0x2B, 0x41, 0x7B, 0xE6, 0x6C, 0x37, 0x10 };
  static const struct { size_t len; uint8_t mac[16]; } examples[] = {
    { 0, { 0xBB, 0x1D, 0x69, 0x29, 0xE9, 0x59, 0x37, 0x28, 0x7F, 0xA3, 0x7D, 0x12, 0x9B, 0x75, 0x67, 0x46 } },
    { 16, { 0x07, 0x0A, 0x16, 0xB4, 0x6B, 0x4D, 0x41, 0x44, 0xF7, 0x9B, 0xDD, 0x9D, 0xD0, 0x4A, 0x28, 0x7C } },
    { 40, { 0xDF, 0xA6, 0x67, 0x47, 0xDE, 0x9A, 0xE6, 0x30, 0x30, 0xCA, 0x32, 0x61, 0x14, 0x97, 0xC8, 0x27 } },
    { 64, { 0x51, 0xF0, 0xBE, 0xBF, 0x7E, 0x3B, 0x9D, 0x92, 0xFC, 0x49, 0x74, 0x17, 0x79, 0x36, 0x3C, 0xFE } },
  };
  for (size_t i = 0; i < sizeof(examples) / sizeof(examples[0]); ++i)
  {
    uint8_t mac[16];
    gdfu_auth_cmac(key, msg, examples[i].len, mac);
    assert(memcmp(mac, examples[i].mac, 16) == 0);
  }
}

static gdfu_auth_keys_t vector_keys(void)
{
  gdfu_auth_keys_t keys;
  gdfu_auth_derive(auth_vector_key, auth_vector_challenge, auth_vector_app_nonce, GDFU_AUTH_TARGET_ID, &keys);
  return keys;
}

static void check_sealed(uint8_t type, uint32_t offset, const uint8_t *payload, size_t len)
{
  gdfu_auth_keys_t const keys = vector_keys();
  uint8_t copy[GDFU_MAX_PAYLOAD];
  memcpy(copy, payload, len);
  assert(gdfu_auth_check(&keys, type, offset, copy, len));
  for (size_t bit = 0; bit < len * 8u; ++bit)
  {
    copy[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
    assert(!gdfu_auth_check(&keys, type, offset, copy, len));
    copy[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
  }
  assert(!gdfu_auth_check(&keys, type + 1u, offset, copy, len));
  assert(!gdfu_auth_check(&keys, type, offset + 1u, copy, len));
  for (size_t n = 0; n < len; ++n) assert(!gdfu_auth_check(&keys, type, offset, copy, n));
}

static void check_data(uint32_t offset, const uint8_t *plain, size_t plain_len, const uint8_t *payload, size_t len)
{
  gdfu_auth_keys_t const keys = vector_keys();
  uint8_t data[GDFU_MAX_PAYLOAD];
  assert(len == plain_len + GDFU_AUTH_TAG_LEN);
  check_sealed(GDFU_PKT_DATA, offset, payload, len);
  memcpy(data, payload, plain_len);
  gdfu_auth_crypt(&keys, offset, data, plain_len);
  assert(memcmp(data, plain, plain_len) == 0);
  gdfu_auth_crypt(&keys, offset, data, plain_len);
  assert(memcmp(data, payload, plain_len) == 0);
}

static void test_vectors(void)
{
  uint8_t fingerprint[GDFU_AUTH_FINGERPRINT_LEN];
  gdfu_auth_fingerprint(auth_vector_key, fingerprint);
  assert(memcmp(fingerprint, auth_vector_fingerprint, sizeof(fingerprint)) == 0);

  gdfu_auth_keys_t const keys = vector_keys();
  assert(memcmp(keys.enc, auth_vector_k_enc, 16) == 0 && memcmp(keys.mac, auth_vector_k_mac, 16) == 0);

  check_sealed(GDFU_PKT_START, 0u, auth_vector_start_payload, sizeof(auth_vector_start_payload));
  check_data(GDFU_AUTH_DATA0_OFFSET, auth_vector_data0_plain, sizeof(auth_vector_data0_plain), auth_vector_data0_payload, sizeof(auth_vector_data0_payload));
  check_data(GDFU_AUTH_DATA1_OFFSET, auth_vector_data1_plain, sizeof(auth_vector_data1_plain), auth_vector_data1_payload, sizeof(auth_vector_data1_payload));
}

static void test_limits(void)
{
  gdfu_auth_keys_t keys = vector_keys();
  uint8_t payload[GDFU_MAX_PAYLOAD + 1u];
  memset(payload, 0x5A, sizeof(payload));
  // The largest payload; a tag without a body and an oversized length are refused.
  gdfu_auth_tag(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_MAX_PAYLOAD - GDFU_AUTH_TAG_LEN, &payload[GDFU_MAX_PAYLOAD - GDFU_AUTH_TAG_LEN]);
  assert(gdfu_auth_check(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_MAX_PAYLOAD));
  assert(!gdfu_auth_check(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_MAX_PAYLOAD + 1u));
  gdfu_auth_tag(&keys, GDFU_PKT_DATA, 0u, payload, 0u, payload);
  assert(!gdfu_auth_check(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_AUTH_TAG_LEN));

  gdfu_auth_keys_t const zero = { { 0 }, { 0 } };
  gdfu_auth_wipe(&keys);
  assert(memcmp(&keys, &zero, sizeof(keys)) == 0);
}

int main(void)
{
  test_aes_stub();
  test_cmac_rfc4493();
  test_vectors();
  test_limits();
  puts("gdfu_auth ok");
  return 0;
}
