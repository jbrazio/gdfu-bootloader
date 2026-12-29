#include "gdfu_radio_port.h"
#include "board.h"

#include "nrf_delay.h"
#include "nrf_gpio.h"
#include "nrfx_spim.h"

static nrfx_spim_t s_spi = NRFX_SPIM_INSTANCE(SX1262_SPI_INSTANCE);
static volatile bool s_spi_done = false;
static bool s_spi_inited = false;

static void spim_event_handler(nrfx_spim_evt_t const *p_event, void *p_context)
{
  (void)p_context;
  if (p_event->type == NRFX_SPIM_EVENT_DONE)
  {
    s_spi_done = true;
  }
}

static int wait_busy(uint32_t timeout_us)
{
  while (nrf_gpio_pin_read(SX1262_BUSY_PIN))
  {
    if (timeout_us == 0)
    {
      return -1;
    }
    nrf_delay_us(1);
    timeout_us--;
  }
  return 0;
}

static bool wait_spi_done(void)
{
  uint32_t timeout_us = 10000;
  while (!s_spi_done)
  {
    if (timeout_us == 0)
    {
      return false;
    }
    nrf_delay_us(1);
    timeout_us--;
  }
  return true;
}

int gdfu_port_cmd_write(const uint8_t *cmd, size_t len)
{
  // The USB DFU timeout puts the radio to sleep without a start; the SPI driver
  // would then wait forever for a transfer that cannot run.
  if (!s_spi_inited || wait_busy(10000) != 0)
  {
    return -1;
  }
  nrf_gpio_pin_clear(SX1262_CS_PIN);
  s_spi_done = false;
  nrfx_spim_xfer_desc_t xfer = NRFX_SPIM_XFER_TX(cmd, len);
  if (nrfx_spim_xfer(&s_spi, &xfer, 0) != NRFX_SUCCESS || !wait_spi_done())
  {
    nrf_gpio_pin_set(SX1262_CS_PIN);
    return -1;
  }
  nrf_gpio_pin_set(SX1262_CS_PIN);
  return 0;
}

int gdfu_port_cmd_read(const uint8_t *wbuf, uint16_t wlen, uint8_t *rbuf, uint16_t rlen)
{
  if (wait_busy(10000) != 0)
  {
    return -1;
  }
  nrf_gpio_pin_clear(SX1262_CS_PIN);

  if (wlen != 0)
  {
    s_spi_done = false;
    nrfx_spim_xfer_desc_t xfer = NRFX_SPIM_XFER_TX(wbuf, wlen);
    if (nrfx_spim_xfer(&s_spi, &xfer, 0) != NRFX_SUCCESS || !wait_spi_done())
    {
      nrf_gpio_pin_set(SX1262_CS_PIN);
      return -1;
    }
#ifdef GDFU_RADIO_LR1110
    // The LR1110 answers in a second transaction, after BUSY falls.
    nrf_gpio_pin_set(SX1262_CS_PIN);
    nrf_delay_us(1); // BUSY rises
#endif
    if (wait_busy(10000) != 0)
    {
      nrf_gpio_pin_set(SX1262_CS_PIN);
      return -1;
    }
    nrf_gpio_pin_clear(SX1262_CS_PIN);
  }

  static uint8_t dummy_tx[4] = {0};
  s_spi_done = false;
  nrfx_spim_xfer_desc_t rxfer = NRFX_SPIM_SINGLE_XFER(dummy_tx, 1, rbuf, rlen);
  if (nrfx_spim_xfer(&s_spi, &rxfer, 0) != NRFX_SUCCESS || !wait_spi_done())
  {
    nrf_gpio_pin_set(SX1262_CS_PIN);
    return -1;
  }

  nrf_gpio_pin_set(SX1262_CS_PIN);
  return 0;
}

/* Optional front-end pins; boards without them (T114) compile to nothing. */
void gdfu_port_front_end_rx(bool on)
{
#ifdef SX1262_RXEN_PIN
  nrf_gpio_pin_write(SX1262_RXEN_PIN, on);
#else
  (void) on;
#endif
}

int gdfu_port_init(void)
{
  if (!s_spi_inited)
  {
#ifdef SX1262_PA_SUPPLY_EN_PIN
    // External PA supply: on before the front end, settles in the delay below.
    nrf_gpio_cfg_output(SX1262_PA_SUPPLY_EN_PIN);
    nrf_gpio_pin_set(SX1262_PA_SUPPLY_EN_PIN);
#endif
#ifdef SX1262_POWER_EN_PIN
    nrf_gpio_cfg_output(SX1262_POWER_EN_PIN);
    nrf_gpio_pin_set(SX1262_POWER_EN_PIN);
#endif
#if defined(SX1262_PA_SUPPLY_EN_PIN) || defined(SX1262_POWER_EN_PIN)
    nrf_delay_ms(10);
#endif
#ifdef SX1262_PA_CSD_PIN
    nrf_gpio_cfg_output(SX1262_PA_CSD_PIN);
    nrf_gpio_pin_set(SX1262_PA_CSD_PIN);
#endif
#ifdef SX1262_PA_CTX_PIN
    nrf_gpio_cfg_output(SX1262_PA_CTX_PIN);
    nrf_gpio_pin_set(SX1262_PA_CTX_PIN);
#endif
#ifdef SX1262_RXEN_PIN
    nrf_gpio_cfg_output(SX1262_RXEN_PIN);
    nrf_gpio_pin_clear(SX1262_RXEN_PIN);
#endif
    nrf_gpio_cfg_output(SX1262_CS_PIN);
    nrf_gpio_pin_set(SX1262_CS_PIN);
    nrf_gpio_cfg_output(SX1262_RESET_PIN);
    nrf_gpio_pin_set(SX1262_RESET_PIN);
    nrf_gpio_cfg_input(SX1262_BUSY_PIN, NRF_GPIO_PIN_NOPULL);
    nrf_gpio_cfg_input(SX1262_DIO1_PIN, NRF_GPIO_PIN_NOPULL);

    nrfx_spim_config_t cfg = {
      .sck_pin = SX1262_SCK_PIN,
      .mosi_pin = SX1262_MOSI_PIN,
      .miso_pin = SX1262_MISO_PIN,
      .ss_pin = NRFX_SPIM_PIN_NOT_USED,
      .irq_priority = 7,
#ifdef GDFU_RADIO_LR1110
      .orc = 0x00, // the LR1110 needs NOP bytes while it answers
#else
      .orc = 0xFF,
#endif
      .frequency = NRF_SPIM_FREQ_8M,
      .mode = NRF_SPIM_MODE_0,
      .bit_order = NRF_SPIM_BIT_ORDER_MSB_FIRST,
    };
    if (nrfx_spim_init(&s_spi, &cfg, spim_event_handler, NULL) != NRFX_SUCCESS)
    {
      return -1;
    }
    s_spi_inited = true;
  }

  nrf_gpio_pin_clear(SX1262_RESET_PIN);
  nrf_delay_ms(2);
  nrf_gpio_pin_set(SX1262_RESET_PIN);
  nrf_delay_ms(15);
  return 0;
}

void gdfu_port_delay_ms(uint32_t ms)
{
  nrf_delay_ms(ms);
}

void gdfu_port_delay_us(uint32_t us)
{
  nrf_delay_us(us);
}

// Microseconds from the 64 MHz DWT cycle counter, accumulated so the result
// wraps at 2^32 like any free-running clock. Callers compare differences over
// a few milliseconds; a gap of more than 67 s between calls loses time once.
uint32_t gdfu_port_micros(void)
{
  static uint32_t last_cycles, cycles_left, micros;
  if ((DWT->CTRL & DWT_CTRL_CYCCNTENA_Msk) == 0u)
  {
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0u;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
    last_cycles = 0u;
  }
  uint32_t const now = DWT->CYCCNT;
  cycles_left += now - last_cycles;
  last_cycles = now;
  micros += cycles_left / 64u;
  cycles_left %= 64u;
  return micros;
}

bool gdfu_port_dio1(void)
{
  return nrf_gpio_pin_read(SX1262_DIO1_PIN) != 0;
}
