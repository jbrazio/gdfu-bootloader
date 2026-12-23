#ifndef DFU_H
#define DFU_H
#include <stdint.h>
#include "dfu_types.h"
typedef void (*dfu_callback_t)(uint32_t packet, uint32_t result, uint8_t *p_data);
uint32_t dfu_init(void);
void dfu_register_callback(dfu_callback_t callback_handler);
uint32_t dfu_start_pkt_handle(dfu_update_packet_t *p_packet);
uint32_t dfu_data_pkt_handle(dfu_update_packet_t *p_packet);
uint32_t dfu_init_pkt_handle(dfu_update_packet_t *p_packet);
uint32_t dfu_image_validate(void);
uint32_t dfu_image_activate(void);
uint32_t dfu_init_pkt_complete(void);
#endif
