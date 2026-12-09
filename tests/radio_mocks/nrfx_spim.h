#pragma once
#include <stddef.h>
#include <stdint.h>
#define NRFX_SPIM_INSTANCE(n) {n}
#define NRFX_SPIM_PIN_NOT_USED UINT32_MAX
#define NRF_SPIM_FREQ_8M 8000000
#define NRF_SPIM_MODE_0 0
#define NRF_SPIM_BIT_ORDER_MSB_FIRST 0
#define NRFX_SPIM_EVENT_DONE 1
#define NRFX_SUCCESS 0
typedef struct { int instance; } nrfx_spim_t;
typedef struct { int type; } nrfx_spim_evt_t;
typedef struct {
  uint32_t sck_pin, mosi_pin, miso_pin, ss_pin;
  int irq_priority, orc, frequency, mode, bit_order;
} nrfx_spim_config_t;
typedef struct {
  const uint8_t *tx;
  size_t tx_len;
  uint8_t *rx;
  size_t rx_len;
} nrfx_spim_xfer_desc_t;
#define NRFX_SPIM_XFER_TX(p, n) {p, n, NULL, 0}
#define NRFX_SPIM_SINGLE_XFER(p, n, r, m) {p, n, r, m}
int nrfx_spim_init(const nrfx_spim_t *, const nrfx_spim_config_t *,
                   void (*handler)(const nrfx_spim_evt_t *, void *), void *);
int nrfx_spim_xfer(const nrfx_spim_t *, const nrfx_spim_xfer_desc_t *, int);
