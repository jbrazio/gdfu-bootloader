MCU_SUB_VARIANT = nrf52840
CFLAGS += -DDEVICE_NAME='"T114_DFU"'
CFLAGS += -DGDFU_BOARD_ID=1

# GFSK radio: GFSK_DFU_TARGET=1 (receiver, profile compiled in) or GFSK_DFU_PROXY=1 (sender, profile chosen at runtime).
ifeq ($(GFSK_DFU_TARGET),1)
CFLAGS += -DGFSK_DFU_TARGET=1
endif

ifeq ($(GFSK_DFU_PROXY),1)
CFLAGS += -DGFSK_DFU_PROXY=1
endif

# Ships a GDFU Proxy image (heltec_t114_companion-<version>) in CI releases.
GDFU_PROXY_BOARD = 1
