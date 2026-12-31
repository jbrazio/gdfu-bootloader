#ifndef PSTORAGE_PLATFORM_H
#define PSTORAGE_PLATFORM_H
#include <stdbool.h>
#include <stdint.h>
#include <string.h>
#define NRF52_SERIES 1
#define NRF_EVT_FLASH_OPERATION_SUCCESS 2
#define NRF_EVT_FLASH_OPERATION_ERROR 3
#define PSTORAGE_FLASH_PAGE_SIZE 4096u
#define PSTORAGE_NUM_OF_PAGES 4
#define PSTORAGE_MIN_BLOCK_SIZE 16
#define PSTORAGE_RAW_MODE_ENABLE
typedef uintptr_t pstorage_block_t;
typedef struct { uint32_t module_id; pstorage_block_t block_id; } pstorage_handle_t;
typedef uint32_t pstorage_size_t;
uint32_t sd_flash_write(uint32_t *dst, uint32_t const *src, uint32_t words);
uint32_t sd_flash_page_erase(uint32_t page);
static inline bool is_word_aligned(void const *p) { return ((uintptr_t)p & 3u) == 0; }
void pstorage_sys_event_handler(uint32_t sys_evt);
#endif
