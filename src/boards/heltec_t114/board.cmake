set(MCU_VARIANT nrf52840)

# GFSK radio: GFSK_DFU_REPEATER=1 (receiver, profile compiled in) or GFSK_DFU_COMPANION=1 (sender, profile chosen at runtime).
set(GFSK_DFU_REPEATER 0 CACHE STRING "Enable GFSK radio DFU")
if (GFSK_DFU_REPEATER STREQUAL "1")
  add_compile_definitions(GFSK_DFU_REPEATER=1)
endif ()
set(GFSK_DFU_COMPANION 0 CACHE STRING "Build the Companion Bootloader")
if (GFSK_DFU_COMPANION STREQUAL "1")
  add_compile_definitions(GFSK_DFU_COMPANION=1)
endif ()
