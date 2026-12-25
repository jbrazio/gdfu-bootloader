#ifndef BOOTLOADER_H
#define BOOTLOADER_H
#include <stdbool.h>
#define DFU_MAGIC_SKIP 0x6d
bool bootloader_app_is_valid(void);
#endif
