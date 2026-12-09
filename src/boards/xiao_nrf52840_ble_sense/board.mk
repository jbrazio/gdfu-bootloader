MCU_SUB_VARIANT = nrf52840
SD_VERSION = 7.3.0
CFLAGS += -DDEVICE_NAME='"XIAO_DFU"'
CFLAGS += -DGDFU_BOARD_ID=7

# GFSK radio: GFSK_DFU_TARGET=1 (receiver, profile compiled in) or GFSK_DFU_PROXY=1 (sender, profile chosen at runtime).
ifeq ($(GFSK_DFU_TARGET),1)
CFLAGS += -DGFSK_DFU_TARGET=1
endif
ifeq ($(GFSK_DFU_PROXY),1)
CFLAGS += -DGFSK_DFU_PROXY=1
endif
