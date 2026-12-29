MCU_SUB_VARIANT = nrf52840
CFLAGS += -DDEVICE_NAME='"T096_DFU"'
CFLAGS += -DGDFU_BOARD_ID=10

# The KCT8103L front end is built for 863-928 MHz, so this board supports
# the 868 and 915 MHz profiles only; CI builds no 433 MHz image for it.
CFLAGS += -DGDFU_PROFILE_MIN=2

# KCT8103L TX gain, about 13 dB (MeshCore heltec_t096: 9 dBm + ~13 dB =
# ~22 dBm output). The HAL subtracts it, so the requested TX power is the
# power at the antenna.
CFLAGS += -DSX1262_PA_TX_GAIN_DB=13

# No Companion Bootloader: its screen layout does not fit the 80-row panel.
ifeq ($(GFSK_DFU_COMPANION),1)
$(error heltec_t096 has no Companion Bootloader: its screen layout does not fit the 80-row panel)
endif

# GFSK radio: GFSK_DFU_REPEATER=1 (receiver, profile compiled in).
ifeq ($(GFSK_DFU_REPEATER),1)
CFLAGS += -DGFSK_DFU_REPEATER=1
endif

