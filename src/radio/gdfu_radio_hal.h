#ifndef GDFU_RADIO_HAL_H
#define GDFU_RADIO_HAL_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gdfu_config.h"

// Poll results for the nonblocking API.
#define GDFU_RADIO_DONE 0
#define GDFU_RADIO_PENDING 1
#define GDFU_RADIO_ERROR (-1)

// Nonblocking API (proxy). configure() validates before touching the chip.
int gdfu_radio_configure(uint8_t profile, uint8_t tx_power_dbm);
uint8_t gdfu_radio_profile(void);
// tx_start keeps the timing of older firmware: the TCXO restarts (5 ms) before
// the frame goes out, so a peer that needs that long to turn around still
// hears it. tx_start_ex(fast = true) skips the restart and only waits until
// GDFU_FAST_TURNAROUND_US after the last received frame; use it only with a
// peer that agreed to the fast link.
int gdfu_radio_tx_start(const uint8_t *data, size_t length);
int gdfu_radio_tx_start_ex(const uint8_t *data, size_t length, bool fast);
int gdfu_radio_tx_poll(void);
int gdfu_radio_rx_start(void);
// DONE: frame copied, *length and *rssi set. PENDING: still listening (CRC
// failures restart RX silently). ERROR: chip or buffer problem; RX stopped.
int gdfu_radio_rx_poll(uint8_t *data, size_t capacity, size_t *length, int8_t *rssi);
// Reads the chip without stopping reception. False: it does not answer, is not
// in RX, or lost its configuration (reset). rx_poll cannot see any of these.
bool gdfu_radio_rx_healthy(void);

// Blocking API (target); built on the calls above with the compiled-in profile.
int gdfu_radio_init(void);
int gdfu_radio_set_tx_power(uint8_t dbm);
int gdfu_radio_send(const uint8_t *buf, size_t len, uint32_t timeout_ms);
int gdfu_radio_send_ex(const uint8_t *buf, size_t len, uint32_t timeout_ms, bool fast);
// Leaves the receiver running after a frame; the next recv continues it.
int gdfu_radio_recv(uint8_t *buf, size_t cap, size_t *out_len, uint32_t timeout_ms);
void gdfu_radio_recover(void);
void gdfu_radio_sleep(void);

#endif
