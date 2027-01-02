MCU_SUB_VARIANT = nrf52840
CFLAGS += -DDEVICE_NAME='"TNM6_DFU"'
CFLAGS += -DGDFU_BOARD_ID=11

# The M6 is sold for 868 and 915 MHz only; CI builds no 433 MHz image for it.
CFLAGS += -DGDFU_PROFILE_MIN=2

# The TCXO runs from 3.3 V: SetDIO3AsTcxoCtrl voltage code 0x07.
CFLAGS += -DSX1262_TCXO_VOLTAGE=0x07

# GFSK radio: GFSK_DFU_REPEATER=1 (receiver, profile compiled in) or GFSK_DFU_COMPANION=1 (sender, profile chosen at runtime).
ifeq ($(GFSK_DFU_REPEATER),1)
CFLAGS += -DGFSK_DFU_REPEATER=1
endif
ifeq ($(GFSK_DFU_COMPANION),1)
CFLAGS += -DGFSK_DFU_COMPANION=1
endif
