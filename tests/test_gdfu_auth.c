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

// The sender's side of gdfu_auth_check().
static void seal_tag(const gdfu_auth_keys_t *keys, uint8_t type, uint8_t *payload, size_t body)
{
  uint8_t msg[5u + GDFU_MAX_PAYLOAD] = { type }, mac[16]; // offset 0
  memcpy(&msg[5], payload, body);
  gdfu_auth_cmac(keys->mac, msg, 5u + body, mac);
  memcpy(&payload[body], mac, GDFU_AUTH_TAG_LEN);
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
  seal_tag(&keys, GDFU_PKT_DATA, payload, GDFU_AUTH_MAX_PLAIN);
  assert(gdfu_auth_check(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_MAX_PAYLOAD));
  assert(!gdfu_auth_check(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_MAX_PAYLOAD + 1u));
  seal_tag(&keys, GDFU_PKT_DATA, payload, 0u);
  assert(!gdfu_auth_check(&keys, GDFU_PKT_DATA, 0u, payload, GDFU_AUTH_TAG_LEN));

  // One byte more than a payload can hold is left alone.
  uint8_t copy[GDFU_AUTH_MAX_PLAIN + 1u];
  memcpy(copy, payload, sizeof(copy));
  gdfu_auth_crypt(&keys, 0u, copy, sizeof(copy));
  assert(memcmp(copy, payload, sizeof(copy)) == 0);

  gdfu_auth_keys_t const zero = { { 0 }, { 0 } };
  gdfu_auth_wipe(&keys);
  assert(memcmp(&keys, &zero, sizeof(keys)) == 0);
}

// ---- key slots in UICR --------------------------------------------------------
#define SLOT_WORDS 5u
static uint32_t s_uicr[32];
static uint8_t s_writes_per_word[32];

static void uicr_erase(void)
{
  memset(s_uicr, 0xFF, sizeof(s_uicr));
  memset(s_writes_per_word, 0, sizeof(s_writes_per_word));
}

static void make_key(uint8_t seed, uint8_t *key)
{
  for (int i = 0; i < 16; ++i) key[i] = (uint8_t)(seed * 16 + i + 1);
}

static void expect(gdfu_auth_state_t state, uint8_t seed)
{
  gdfu_auth_slot_t slot;
  memset(&slot, 0xA5, sizeof(slot));
  gdfu_auth_select(s_uicr, &slot);
  assert(slot.state == state);
  uint8_t key[16] = { 0 }, fingerprint[4] = { 0 };
  if (state == GDFU_AUTH_ACTIVE)
  {
    make_key(seed, key);
    gdfu_auth_fingerprint(key, fingerprint);
    assert(memcmp(&s_uicr[slot.index * SLOT_WORDS], key, 16) == 0);
  }
  assert(memcmp(slot.key, key, 16) == 0 && memcmp(slot.fingerprint, fingerprint, 4) == 0);
}

// The firmware's writes, one word at a time. s_power_loss_after counts down;
// at zero the remaining writes do not happen.
static int s_power_loss_after;
static void write_word(size_t i, uint32_t value)
{
  if (s_power_loss_after == 0) return;
  s_power_loss_after--;
  assert(++s_writes_per_word[i] <= 2); // nWRITE
  s_uicr[i] &= value;
}

// `set gdfu.key none`: used slots without a commit word first, then the
// others, both from the lowest index. Returns the number of writes.
static int clear_slots(void)
{
  int writes = 0;
  uint32_t before[30];
  memcpy(before, s_uicr, sizeof(before));
  for (int committed = 0; committed <= 1; ++committed)
    for (size_t slot = 0; slot < GDFU_AUTH_SLOTS; ++slot)
    {
      const uint32_t *w = &before[slot * SLOT_WORDS];
      bool used = false;
      for (size_t i = 0; i < SLOT_WORDS; ++i) used |= w[i] != 0xFFFFFFFFu;
      if (!used || (w[4] != 0xFFFFFFFFu) != (committed != 0)) continue;
      for (size_t i = 0; i < SLOT_WORDS; ++i)
        if (w[i] != 0u) { write_word(slot * SLOT_WORDS + i, 0u); ++writes; }
    }
  return writes;
}

// Puts a complete slot in place, whatever the other slots hold.
static void put_slot(size_t slot, uint8_t seed)
{
  uint8_t key[16];
  make_key(seed, key);
  memcpy(&s_uicr[slot * SLOT_WORDS], key, 16);
  gdfu_auth_fingerprint(key, (uint8_t *)&s_uicr[slot * SLOT_WORDS + 4u]);
}

static void set_key(uint8_t seed)
{
  size_t slot = 0;
  for (size_t i = 0; i < 30; ++i) if (s_uicr[i] != 0xFFFFFFFFu) slot = i / SLOT_WORDS + 1;
  assert(slot < 6);
  uint32_t words[SLOT_WORDS];
  uint8_t key[16];
  make_key(seed, key);
  memcpy(words, key, 16);
  gdfu_auth_fingerprint(key, (uint8_t *)&words[4]);
  for (size_t i = 0; i < SLOT_WORDS; ++i) write_word(slot * SLOT_WORDS + i, words[i]);
  // Older slots: every word not already zero.
  for (size_t i = 0; i < slot * SLOT_WORDS; ++i) if (s_uicr[i] != 0u) write_word(i, 0u);
}

static void test_slots(void)
{
  s_power_loss_after = -1;
  uicr_erase();
  expect(GDFU_AUTH_NO_KEY, 0);
  s_uicr[30] = s_uicr[31] = 0u; // reserved words mean nothing
  expect(GDFU_AUTH_NO_KEY, 0);

  // One valid slot; key words without a commit word above it change nothing.
  uicr_erase();
  set_key(1);
  expect(GDFU_AUTH_ACTIVE, 1);
  s_uicr[5] = s_uicr[6] = 0x12345678u;
  expect(GDFU_AUTH_ACTIVE, 1);
  // Key words alone: no key.
  for (int i = 0; i < 5; ++i) s_uicr[i] = 0xFFFFFFFFu;
  expect(GDFU_AUTH_NO_KEY, 0);

  // Two valid slots (power loss before the older one is cleared): the highest wins.
  uicr_erase();
  set_key(1);
  s_power_loss_after = 5;
  set_key(2);
  s_power_loss_after = -1;
  assert(s_uicr[0] != 0u);
  expect(GDFU_AUTH_ACTIVE, 2);

  // A commit word that does not match: locked alone, ignored next to a valid slot.
  s_uicr[9] ^= 1u;
  expect(GDFU_AUTH_ACTIVE, 1);
  s_uicr[4] ^= 0x100u;
  expect(GDFU_AUTH_LOCKED, 0);

  // All six slots used, then cleared, and no key again.
  uicr_erase();
  for (uint8_t k = 1; k <= 6; ++k)
  {
    set_key(k);
    expect(GDFU_AUTH_ACTIVE, k);
    for (size_t i = 0; i < (k - 1u) * SLOT_WORDS; ++i) assert(s_uicr[i] == 0u);
  }
  clear_slots();
  expect(GDFU_AUTH_NO_KEY, 0);

  // A key set after a clear.
  uicr_erase();
  set_key(1);
  clear_slots();
  expect(GDFU_AUTH_NO_KEY, 0);
  set_key(2);
  expect(GDFU_AUTH_ACTIVE, 2);
}

// Slots 4 to 6 (index 3 to 5) are for keys set over a cable, so there can be
// empty slots below the active one. The selection makes no difference.
static void test_cable_slots(void)
{
  gdfu_auth_slot_t slot;

  // Slots 1 to 3 empty, a key in slot 4.
  uicr_erase();
  put_slot(3, 4);
  expect(GDFU_AUTH_ACTIVE, 4);
  gdfu_auth_select(s_uicr, &slot);
  assert(slot.index == 3u);

  // A key in slot 2 and a cleared slot 4: cleared is not damaged, slot 2 stays active.
  uicr_erase();
  put_slot(1, 2);
  memset(&s_uicr[3u * SLOT_WORDS], 0, SLOT_WORDS * sizeof(uint32_t));
  expect(GDFU_AUTH_ACTIVE, 2);
  gdfu_auth_select(s_uicr, &slot);
  assert(slot.index == 1u);
}

static void test_slot_power_loss(void)
{
  // Set key 2 over key 1: key 1 until the commit word is written, then key 2.
  for (int writes = 0; writes <= 10; ++writes)
  {
    uicr_erase();
    s_power_loss_after = -1;
    set_key(1);
    s_power_loss_after = writes;
    set_key(2);
    expect(GDFU_AUTH_ACTIVE, writes < 5 ? 1 : 2);
  }
  // The first key: no key until its commit word is written.
  for (int writes = 0; writes <= 5; ++writes)
  {
    uicr_erase();
    s_power_loss_after = writes;
    set_key(1);
    expect(writes < 5 ? GDFU_AUTH_NO_KEY : GDFU_AUTH_ACTIVE, 1);
  }
  // Clear with two committed slots, 1 (older) and 2 (active): never key 1, and
  // no key only after the last write.
  for (int writes = 0; writes <= 10; ++writes)
  {
    uicr_erase();
    s_power_loss_after = -1;
    set_key(1);
    s_power_loss_after = 5;
    set_key(2);
    s_power_loss_after = writes;
    assert(clear_slots() == 10);
    if (writes <= 5) expect(GDFU_AUTH_ACTIVE, 2);
    else expect(writes < 10 ? GDFU_AUTH_LOCKED : GDFU_AUTH_NO_KEY, 0);
    // The command sent again finishes the clear.
    s_power_loss_after = -1;
    clear_slots();
    expect(GDFU_AUTH_NO_KEY, 0);
  }
  // Clear with key 1 active and, above it, a slot that lost power before its
  // commit word: key 1 stays until its own slot is cleared, and there is no
  // key only after the last write.
  for (int writes = 0; writes <= 10; ++writes)
  {
    uicr_erase();
    s_power_loss_after = -1;
    set_key(1);
    s_power_loss_after = 3;
    set_key(2);
    s_power_loss_after = writes;
    assert(clear_slots() == 10);
    if (writes <= 5) expect(GDFU_AUTH_ACTIVE, 1);
    else expect(writes < 10 ? GDFU_AUTH_LOCKED : GDFU_AUTH_NO_KEY, 0);
    s_power_loss_after = -1;
    clear_slots();
    expect(GDFU_AUTH_NO_KEY, 0);
  }
}

int main(void)
{
  test_slots();
  test_cable_slots();
  test_slot_power_loss();
  test_aes_stub();
  test_cmac_rfc4493();
  test_vectors();
  test_limits();
  puts("gdfu_auth ok");
  return 0;
}
