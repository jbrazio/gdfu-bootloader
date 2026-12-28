MCU_SUB_VARIANT = nrf52840
SD_VERSION = 7.3.0
CFLAGS += -DDEVICE_NAME='"T1KE_DFU"'

# LR1110 radio, 868 and 915 MHz only.
GDFU_RADIO_HAL = gdfu_radio_hal_lr1110
CFLAGS += -DGDFU_RADIO_LR1110=1
CFLAGS += -DGDFU_PROFILE_MIN=2

# A personal tracker, so it only sends updates (Companion Bootloader).
ifeq ($(GFSK_DFU_REPEATER),1)
$(error t1000_e has no repeater bootloader: use GFSK_DFU_COMPANION=1)
endif

ifeq ($(GFSK_DFU_COMPANION),1)
CFLAGS += -DGFSK_DFU_COMPANION=1
endif

# Ships a Companion Bootloader image (t1000_e_companion-<version>) in CI releases.
GDFU_PROXY_BOARD = 1
