#ifndef GDFU_AUTH_H
#define GDFU_AUTH_H

// Cryptography of the authenticated transfer (docs/PROTOCOL_AUTH.md). AES-128
// is the only cipher: AES-CMAC (RFC 4493) for keys and tags, CTR for DATA.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gdfu_config.h"

#define GDFU_AUTH_KEY_LEN 16u
#define GDFU_AUTH_CHALLENGE_LEN 16u
#define GDFU_AUTH_NONCE_LEN 8u
#define GDFU_AUTH_FINGERPRINT_LEN 4u
#define GDFU_AUTH_TAG_LEN 8u
#define GDFU_AUTH_MAX_PLAIN (GDFU_MAX_PAYLOAD - GDFU_AUTH_TAG_LEN)

typedef struct
{
  uint8_t enc[GDFU_AUTH_KEY_LEN];
  uint8_t mac[GDFU_AUTH_KEY_LEN];
} gdfu_auth_keys_t;

// Device key slots in the UICR customer registers: six slots of five words,
// 16 key bytes and a commit word that holds the fingerprint. The firmware
// writes them; the bootloader only reads. The last two registers are reserved.
#define GDFU_AUTH_SLOTS 6u
#define GDFU_AUTH_SLOT_WORDS 5u

typedef enum
{
  GDFU_AUTH_NO_KEY = 0, // plain updates, as before keys existed
  GDFU_AUTH_ACTIVE,
  GDFU_AUTH_LOCKED,     // a slot is damaged and none is valid: refuse every update
} gdfu_auth_state_t;

typedef struct
{
  gdfu_auth_state_t state;
  uint8_t index; // slot of the active key
  uint8_t key[GDFU_AUTH_KEY_LEN];                 // zero unless ACTIVE
  uint8_t fingerprint[GDFU_AUTH_FINGERPRINT_LEN]; // zero unless ACTIVE
} gdfu_auth_slot_t;

// uicr: the 32 customer words.
void gdfu_auth_select(const uint32_t *uicr, gdfu_auth_slot_t *out);

void gdfu_auth_cmac(const uint8_t *key, const uint8_t *msg, size_t len, uint8_t *out);
void gdfu_auth_fingerprint(const uint8_t *key, uint8_t *out);
void gdfu_auth_derive(const uint8_t *key, const uint8_t *challenge, const uint8_t *nonce, uint32_t target_id,
                      gdfu_auth_keys_t *out);
// True when the last 8 bytes of the payload are the tag of the bytes before
// them, of which there must be at least one.
bool gdfu_auth_check(const gdfu_auth_keys_t *keys, uint8_t type, uint32_t offset, const uint8_t *payload, size_t len);
// Encrypts or decrypts in place. Leaves more than GDFU_AUTH_MAX_PLAIN bytes alone.
void gdfu_auth_crypt(const gdfu_auth_keys_t *keys, uint32_t offset, uint8_t *data, size_t len);
// Constant-time compare of two tags.
bool gdfu_auth_tag_equal(const uint8_t *a, const uint8_t *b);
void gdfu_auth_wipe(gdfu_auth_keys_t *keys);

// Port: gdfu_auth_port_nrf.c on the target, tests/target_stubs/aes128.h on the host.
void gdfu_port_aes128(const uint8_t *key, const uint8_t *in, uint8_t *out); // in and out may be the same block
void gdfu_port_random(uint8_t *out, size_t len);

#endif
