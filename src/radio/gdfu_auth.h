#ifndef GDFU_AUTH_H
#define GDFU_AUTH_H

// Cryptography of the authenticated transfer (docs/PROTOCOL_AUTH.md). AES-128
// is the only cipher: AES-CMAC (RFC 4493) for keys and tags, CTR for DATA.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define GDFU_AUTH_KEY_LEN 16u
#define GDFU_AUTH_CHALLENGE_LEN 16u
#define GDFU_AUTH_NONCE_LEN 8u
#define GDFU_AUTH_FINGERPRINT_LEN 4u
#define GDFU_AUTH_TAG_LEN 8u

typedef struct
{
  uint8_t enc[GDFU_AUTH_KEY_LEN];
  uint8_t mac[GDFU_AUTH_KEY_LEN];
} gdfu_auth_keys_t;

void gdfu_auth_cmac(const uint8_t *key, const uint8_t *msg, size_t len, uint8_t *out);
void gdfu_auth_fingerprint(const uint8_t *key, uint8_t *out);
void gdfu_auth_derive(const uint8_t *key, const uint8_t *challenge, const uint8_t *nonce, uint32_t target_id,
                      gdfu_auth_keys_t *out);
// len: at most GDFU_MAX_PAYLOAD.
void gdfu_auth_tag(const gdfu_auth_keys_t *keys, uint8_t type, uint32_t offset, const uint8_t *body, size_t len,
                   uint8_t *out);
// True when the last 8 bytes of the payload are the tag of the bytes before
// them, of which there must be at least one.
bool gdfu_auth_check(const gdfu_auth_keys_t *keys, uint8_t type, uint32_t offset, const uint8_t *payload, size_t len);
// Encrypts or decrypts in place.
void gdfu_auth_crypt(const gdfu_auth_keys_t *keys, uint32_t offset, uint8_t *data, size_t len);
// Constant-time compare of two tags.
bool gdfu_auth_tag_equal(const uint8_t *a, const uint8_t *b);
void gdfu_auth_wipe(gdfu_auth_keys_t *keys);

// Port: gdfu_auth_port_nrf.c on the target, tests/target_stubs/aes128.h on the host.
void gdfu_port_aes128(const uint8_t *key, const uint8_t *in, uint8_t *out); // in and out may be the same block
void gdfu_port_random(uint8_t *out, size_t len);

#endif
