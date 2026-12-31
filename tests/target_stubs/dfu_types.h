// Host stand-in for the SDK11 DFU types used by dfu_transport_radio.c.
#ifndef DFU_TYPES_H
#define DFU_TYPES_H
#include <stdint.h>

#define INIT_PACKET 0x01
#define START_PACKET 0x03
#define DATA_PACKET 0x04
#define DFU_UPDATE_SD 0x01
#define DFU_UPDATE_BL 0x02
#define DFU_UPDATE_APP 0x04
#define DFU_IMAGE_MAX_SIZE_FULL 0xA0000u
#define DFU_BL_IMAGE_MAX_SIZE 0x8000u
extern uint8_t g_bank0[];
#define DFU_BANK_0_REGION_START ((uintptr_t) g_bank0)

typedef struct
{
  uint8_t dfu_update_mode;
  uint32_t sd_image_size;
  uint32_t bl_image_size;
  uint32_t app_image_size;
} dfu_start_packet_t;

typedef struct
{
  uint32_t packet_length;
  uint32_t *p_data_packet;
} dfu_data_packet_t;

typedef struct
{
  uint32_t packet_type;
  union
  {
    dfu_data_packet_t data_packet;
    dfu_start_packet_t *start_packet;
  } params;
} dfu_update_packet_t;
#endif
