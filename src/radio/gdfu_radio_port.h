#ifndef GDFU_RADIO_PORT_H
#define GDFU_RADIO_PORT_H

// Board/MCU side of the SX1262 and LR1110 HALs: SPI transactions, GPIO and delays.
// gdfu_radio_port_nrf.c implements it on nrfx; host tests supply a fake.

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

int gdfu_port_init(void);                       // pins, SPI, hardware reset pulse
void gdfu_port_delay_ms(uint32_t ms);
void gdfu_port_delay_us(uint32_t us);
uint32_t gdfu_port_micros(void);                // free-running, wraps
bool gdfu_port_dio1(void);                      // IRQ line level
void gdfu_port_front_end_rx(bool on);           // optional RXEN pin
int gdfu_port_cmd_write(const uint8_t *cmd, size_t len);
// Writes wbuf, then reads rlen bytes (rbuf[0] is the radio status byte).
// wlen 0 reads without a command (LR1110 status).
int gdfu_port_cmd_read(const uint8_t *wbuf, uint16_t wlen, uint8_t *rbuf, uint16_t rlen);

#endif
