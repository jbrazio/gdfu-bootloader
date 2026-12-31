#ifndef BOARDS_H
#define BOARDS_H
#include <stdint.h>
enum { STATE_BLE_DISCONNECTED = 1, STATE_GFSK_ADVERTISING = 2 };
void led_state(uint32_t state);
#endif
