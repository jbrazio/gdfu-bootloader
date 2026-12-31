#pragma once
#include <stdbool.h>
#include <stdint.h>

typedef struct { bool started; uint32_t feeds[8]; } NRF_WDT_Type;
extern NRF_WDT_Type *NRF_WDT;
static inline bool nrf_wdt_started(NRF_WDT_Type *wdt) { return wdt->started; }
static inline void nrf_wdt_reload_request_set(NRF_WDT_Type *wdt, uint32_t channel) { wdt->feeds[channel]++; }
