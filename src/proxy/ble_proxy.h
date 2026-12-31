#ifndef BLE_PROXY_H
#define BLE_PROXY_H

#include <stdbool.h>
#include <stdint.h>

// SoftDevice GATT front end for the GDFU Proxy service. Requires the BLE
// stack to be enabled (ble_stack_init in main.c) before ble_proxy_init.
uint32_t ble_proxy_init(void);
// Flushes pending notifications; call from the main loop.
void ble_proxy_poll(void);
bool ble_proxy_connected(void);
// Drops the current connection, if any; advertising restarts on the disconnect event.
void ble_proxy_disconnect(void);
// Advertised name and screen title, "GDFU 0xCDDEEFF"; empty before ble_proxy_init.
const char *ble_proxy_name(void);

#endif
