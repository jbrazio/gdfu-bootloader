#include <assert.h>
#include <stdlib.h>
#include "sdk_common.h"
#include "nrf_error.h"
#include "pstorage.h"

#define BASE 0x26000u
#define PAGES 8u
#define PACKET 244u
#define PACKETS (PAGES * PSTORAGE_FLASH_PAGE_SIZE / PACKET)

extern uint8_t *dfu_page_erased;
extern uint32_t dfu_image_page_count, dfu_base_address;

static uint8_t flash[PAGES * PSTORAGE_FLASH_PAGE_SIZE], image[PACKETS * PACKET];
static uint32_t pool[HCI_RX_BUF_QUEUE_SIZE][PACKET / 4]; // one buffer per packet the pool can hold
static uint8_t erased[PAGES];
static enum { IDLE, WRITE, ERASE } op;
static uint32_t op_offset, op_size, stored;
static uint8_t const *op_source;

uint32_t sd_flash_write(uint32_t *dst, uint32_t const *src, uint32_t words) {
  if (op != IDLE) return NRF_ERROR_BUSY;
  op = WRITE;
  op_offset = (uint32_t)(uintptr_t)dst - BASE;
  op_source = (uint8_t const *)src;
  op_size = words * 4;
  return NRF_SUCCESS;
}

uint32_t sd_flash_page_erase(uint32_t page) {
  if (op != IDLE) return NRF_ERROR_BUSY;
  op = ERASE;
  op_offset = page * PSTORAGE_FLASH_PAGE_SIZE - BASE;
  return NRF_SUCCESS;
}

static void complete_flash_operation(void) {
  if (op == ERASE) memset(flash + op_offset, 0xFF, PSTORAGE_FLASH_PAGE_SIZE);
  else for (uint32_t i = 0; i < op_size; i++) flash[op_offset + i] &= op_source[i];
  op = IDLE;
  pstorage_sys_event_handler(NRF_EVT_FLASH_OPERATION_SUCCESS);
}

static void on_stored(pstorage_handle_t *handle, uint8_t op_code, uint32_t result, uint8_t *data, uint32_t length) {
  (void)handle;
  if (op_code != PSTORAGE_STORE_OP_CODE) return;
  assert(result == NRF_SUCCESS && length == PACKET);
  assert(data == (uint8_t *)pool[stored % HCI_RX_BUF_QUEUE_SIZE]); // released in arrival order
  stored++;
}

// Up to `window` packets wait for flash. They arrive one by one as buffers free up, or in groups once all are stored.
static void burst(uint32_t window, bool grouped) {
  pstorage_module_param_t module = {.cb = on_stored};
  pstorage_handle_t handle;
  uint32_t sent = 0;
  stored = 0;
  memset(flash, 0, sizeof flash);
  memset(erased, 0, sizeof erased);
  assert(pstorage_init() == NRF_SUCCESS && pstorage_register(&module, &handle) == NRF_SUCCESS);
  handle.block_id = BASE;
  dfu_base_address = BASE;
  dfu_image_page_count = PAGES;
  dfu_page_erased = erased;
  while (stored < PACKETS) {
    bool refill = !grouped || sent == stored;
    for (; refill && sent < PACKETS && sent - stored < window; sent++) {
      uint8_t *buffer = (uint8_t *)pool[sent % HCI_RX_BUF_QUEUE_SIZE];
      memcpy(buffer, image + sent * PACKET, PACKET);
      assert(pstorage_store(&handle, buffer, PACKET, sent * PACKET) == NRF_SUCCESS);
    }
    assert(op != IDLE); // a lost erase leaves the update waiting forever
    complete_flash_operation();
  }
  assert(memcmp(flash, image, sizeof image) == 0);
}

int main(void) {
  srand(1);
  for (uint32_t i = 0; i < sizeof image; i++) image[i] = (uint8_t)rand();
  for (uint32_t window = 1; window <= HCI_RX_BUF_QUEUE_SIZE; window++) {
    burst(window, false);
    burst(window, true);
  }
  return 0;
}
