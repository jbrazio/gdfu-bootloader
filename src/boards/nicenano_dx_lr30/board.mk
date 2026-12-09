MCU_SUB_VARIANT = nrf52840
SD_VERSION = 6.1.1
CFLAGS += -DDEVICE_NAME='"DXLR30_DFU"'
CFLAGS += -DGDFU_BOARD_ID=8

# Preserve ExtraFS and application data in [0xD4000, 0xF4000).
DFU_APP_DATA_RESERVED = 32*4096

# The generic debug layout removes data reservations and must not be used here.
ifeq ($(DEBUG),1)
$(error nicenano_dx_lr30 does not support the generic DEBUG=1 flash layout)
endif

ifeq ($(GFSK_DFU_ENABLED),1)
CFLAGS += -DGFSK_DFU_ENABLED=1
endif
