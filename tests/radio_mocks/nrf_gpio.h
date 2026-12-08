#pragma once
#include <stdint.h>
#define NRF_GPIO_PIN_NOPULL 0
void nrf_gpio_cfg_output(uint32_t pin);
void nrf_gpio_cfg_input(uint32_t pin, int pull);
void nrf_gpio_pin_set(uint32_t pin);
void nrf_gpio_pin_clear(uint32_t pin);
void nrf_gpio_pin_write(uint32_t pin, uint32_t value);
uint32_t nrf_gpio_pin_read(uint32_t pin);
