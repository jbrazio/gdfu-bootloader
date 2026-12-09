// Exercise the real HAL against SPI/GPIO fakes, including failure cleanup.
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "board.h"
#include "gdfu_radio_hal.h"
#include "nrf_gpio.h"
#include "nrfx_spim.h"

static unsigned pins[64];
static int fail_command = -1;
static int last_command;
static int dio1;
static int busy;
static int rx_length = 4;
static int tcxo_commands;
static int dio2_value = -1;
static unsigned tx_seen, rx_seen;
static void (*spi_handler)(const nrfx_spim_evt_t *, void *);

static void assert_off(void)
{
#ifdef SX1262_TXEN_PIN
  assert(pins[SX1262_TXEN_PIN] == 0);
#endif
#ifdef SX1262_RXEN_PIN
  assert(pins[SX1262_RXEN_PIN] == 0);
#endif
}

void nrf_gpio_pin_write(uint32_t pin, uint32_t value)
{
  assert(pin < 64);
  pins[pin] = value;
#if defined(SX1262_TXEN_PIN) && defined(SX1262_RXEN_PIN)
  assert(!(pins[SX1262_TXEN_PIN] && pins[SX1262_RXEN_PIN]));
#endif
}
void nrf_gpio_pin_set(uint32_t pin) { nrf_gpio_pin_write(pin, 1); }
void nrf_gpio_pin_clear(uint32_t pin) { nrf_gpio_pin_write(pin, 0); }
void nrf_gpio_cfg_output(uint32_t pin) { assert(pin < 64); }
void nrf_gpio_cfg_input(uint32_t pin, int pull) { (void)pull; assert(pin < 64); }
uint32_t nrf_gpio_pin_read(uint32_t pin)
{
  if (pin == SX1262_BUSY_PIN) return (uint32_t)busy;
  if (pin == SX1262_DIO1_PIN) return (uint32_t)dio1;
  assert(pin < 64);
  return pins[pin];
}
void nrf_delay_ms(uint32_t ms) { (void)ms; }
void nrf_delay_us(uint32_t us) { (void)us; }

int nrfx_spim_init(const nrfx_spim_t *spi, const nrfx_spim_config_t *cfg,
                   void (*handler)(const nrfx_spim_evt_t *, void *), void *ctx)
{
  (void)spi; (void)ctx;
  assert(cfg->sck_pin == SX1262_SCK_PIN);
  assert(cfg->mosi_pin == SX1262_MOSI_PIN);
  assert(cfg->miso_pin == SX1262_MISO_PIN);
  assert_off();
  spi_handler = handler;
  return NRFX_SUCCESS;
}

int nrfx_spim_xfer(const nrfx_spim_t *spi, const nrfx_spim_xfer_desc_t *xfer, int flags)
{
  (void)spi; (void)flags;
  if (!xfer->rx)
  {
    last_command = xfer->tx[0];
    if (last_command == 0x97) tcxo_commands++;
    if (last_command == 0x9D) dio2_value = xfer->tx[1];
    if (last_command == 0x83)
    {
      tx_seen++;
#ifdef SX1262_TXEN_PIN
      assert(pins[SX1262_TXEN_PIN] == 1);
#endif
#ifdef SX1262_RXEN_PIN
      assert(pins[SX1262_RXEN_PIN] == 0);
#endif
    }
    if (last_command == 0x82)
    {
      rx_seen++;
#ifdef SX1262_RXEN_PIN
      assert(pins[SX1262_RXEN_PIN] == 1);
#endif
#ifdef SX1262_TXEN_PIN
      assert(pins[SX1262_TXEN_PIN] == 0);
#endif
    }
    if (last_command == fail_command) return -1;
  }
  else
  {
    memset(xfer->rx, 0, xfer->rx_len);
    if (last_command == 0x13) xfer->rx[1] = (uint8_t)rx_length;
    if (last_command == 0x1E) memset(xfer->rx + 1, 0xA5, xfer->rx_len - 1);
  }
  nrfx_spim_evt_t event = {NRFX_SPIM_EVENT_DONE};
  spi_handler(&event, NULL);
  return NRFX_SUCCESS;
}

int main(void)
{
  uint8_t data[8] = {0};
  size_t received = 0;
  assert(gdfu_radio_init() == 0);
#if defined(SX1262_DIO3_AS_TCXO) && SX1262_DIO3_AS_TCXO == 0
  assert(tcxo_commands == 0);
#else
  assert(tcxo_commands == 1);
#endif
#ifdef SX1262_DIO2_AS_RF_SWITCH
  assert(dio2_value == SX1262_DIO2_AS_RF_SWITCH);
#else
  assert(dio2_value == 1);
#endif
  dio1 = 1;
  assert(gdfu_radio_send(data, sizeof(data), 2) == 0);
  assert(tx_seen == 1);
  assert_off();
  assert(gdfu_radio_recv(data, sizeof(data), &received, 2) == 0);
  assert(received == 4 && data[0] == 0xA5);
  assert(rx_seen == 1);
  assert_off();

  // Timeout and SPI failures must never leave the external PA/RX enabled.
  dio1 = 0;
  assert(gdfu_radio_send(data, sizeof(data), 2) != 0);
  assert_off();
  assert(gdfu_radio_recv(data, sizeof(data), &received, 2) != 0);
  assert_off();
  dio1 = 1;
  const int tx_errors[] = {0x0E, 0x83};
  for (size_t i = 0; i < sizeof(tx_errors)/sizeof(tx_errors[0]); i++)
  {
    fail_command = tx_errors[i];
    assert(gdfu_radio_send(data, sizeof(data), 2) != 0);
    assert_off();
  }
  const int rx_errors[] = {0x82, 0x13, 0x1E};
  for (size_t i = 0; i < sizeof(rx_errors)/sizeof(rx_errors[0]); i++)
  {
    fail_command = rx_errors[i];
    assert(gdfu_radio_recv(data, sizeof(data), &received, 2) != 0);
    assert_off();
  }
  fail_command = -1;
  rx_length = 0;
  assert(gdfu_radio_recv(data, sizeof(data), &received, 2) != 0);
  assert_off();
  rx_length = 9;
  assert(gdfu_radio_recv(data, sizeof(data), &received, 2) != 0);
  assert_off();
  busy = 1;
  assert(gdfu_radio_send(data, sizeof(data), 2) != 0);
  assert_off();
  busy = 0;
  gdfu_radio_sleep();
  assert_off();
  assert(gdfu_radio_init() == 0);
  assert_off();
  puts("HAL front-end and oscillator tests passed");
  return 0;
}
