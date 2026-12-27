#ifndef GDFU_PROXY_H
#define GDFU_PROXY_H

// GDFU Proxy core: the BLE contract from gdfu-proxy/docs/PROTOCOL_BLE.md on
// one side, the GFSK sender state machine on the other. Transport-agnostic:
// ble_proxy.c feeds writes in and reads values out; gdfu_proxy_poll() drives
// the radio through gdfu_radio_hal.h start/poll calls.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gdfu_config.h"
#include "gdfu_proxy_state.h"

// Characteristic IDs: the 16-bit suffix of 7e4c2a10-8b31-4f9d-a600-0000xxxx.
#define GDFU_CHAR_VERSION_CAPS    0x0001u
#define GDFU_CHAR_RELEASE_VERSION 0x0002u
#define GDFU_CHAR_RADIO_CONFIG    0x0010u
#define GDFU_CHAR_TX_POWER        0x0011u
#define GDFU_CHAR_DISCOVERY       0x0020u
#define GDFU_CHAR_TARGET_AUTH     0x0021u
#define GDFU_CHAR_COMMAND         0x0030u
#define GDFU_CHAR_DATA_STREAM     0x0031u
#define GDFU_CHAR_STATUS          0x0032u

#define GDFU_PROXY_STATUS_IDLE      0x01u
#define GDFU_PROXY_STATUS_BUSY      0x02u
#define GDFU_PROXY_STATUS_STREAMING 0x03u
#define GDFU_PROXY_STATUS_ERROR     0x04u

#define GDFU_PROXY_CMD_SELECT_TARGET 1u
#define GDFU_PROXY_CMD_START_DFU     2u
#define GDFU_PROXY_CMD_ABORT         3u
#define GDFU_PROXY_CMD_RESET_RADIO   4u
#define GDFU_PROXY_CMD_FINISH_DFU    5u
#define GDFU_PROXY_CMD_REBOOT_TO_APP 6u

#define GDFU_PROXY_QUEUE_CHUNKS 8u
#define GDFU_PROXY_STATUS_LEN 11u
// [count], count entries of 8 bytes, count board IDs, count capability bytes.
#define GDFU_PROXY_DISCOVERY_MAX_LEN (1u + GDFU_PROXY_DISCOVERY_CAPACITY * 10u)

typedef struct
{
  uint8_t status;      // GDFU_PROXY_STATUS_*
  uint8_t last_error;
  uint32_t target_id;  // 0 = none selected
  uint8_t profile;
  uint32_t frequency_hz;
  uint32_t rx_bandwidth_hz;
  uint8_t queue_count;
  uint16_t error_count;
  uint32_t confirmed_bytes;
  uint32_t total_bytes;
  bool flashing;       // session streaming, whatever the queue depth
  bool rf_busy;        // frame on air or ACK window open; don't block the CPU
} gdfu_proxy_status_t;

void gdfu_proxy_start(void);
void gdfu_proxy_poll(uint32_t now_ms);
void gdfu_proxy_disconnect(void);
void gdfu_proxy_write(uint16_t characteristic, const uint8_t *data, size_t length);
size_t gdfu_proxy_read(uint16_t characteristic, uint8_t *data, size_t capacity);
void gdfu_proxy_status(gdfu_proxy_status_t *out);
// True once the app wrote REBOOT_TO_APP while idle. The platform then closes
// the link and resets into the installed application.
bool gdfu_proxy_reboot_requested(void);

// Implemented by the BLE layer: the value of `characteristic` changed and
// should be notified if a client subscribed.
void ble_proxy_notify(uint16_t characteristic);
// Implemented by the platform: 64-bit random session ID source.
uint64_t gdfu_proxy_random_u64(void);

#endif
