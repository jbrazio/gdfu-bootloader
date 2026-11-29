MCU_SUB_VARIANT = nrf52840
CFLAGS += -DDEVICE_NAME='"T114_DFU"'
CFLAGS += -DGDFU_BOARD_ID=1

# GFSK radio transport is opt-in (profile selected compile-time).
ifeq ($(GFSK_DFU_ENABLED),1)
CFLAGS += -DGFSK_DFU_ENABLED=1
endif

