MCU_SUB_VARIANT = nrf52840
CFLAGS += -DDEVICE_NAME='"3401_DFU"'
CFLAGS += -DGDFU_BOARD_ID=4

# GFSK radio: GFSK_DFU_REPEATER=1 (receiver, profile compiled in) or GFSK_DFU_COMPANION=1 (sender, profile chosen at runtime).
ifeq ($(GFSK_DFU_REPEATER),1)
CFLAGS += -DGFSK_DFU_REPEATER=1
endif
ifeq ($(GFSK_DFU_COMPANION),1)
CFLAGS += -DGFSK_DFU_COMPANION=1
endif

# Ships a Companion Bootloader image (wiscore_rak3401_companion-<version>) in CI releases.
# No DFU button: it starts on a request from the installed firmware (ZephCore `start ota`)
# or when no valid firmware is installed.
GDFU_PROXY_BOARD = 1
