set(MCU_VARIANT nrf52840)

# GFSK radio: GFSK_DFU_TARGET=1 (receiver, profile compiled in) or GFSK_DFU_PROXY=1 (sender, profile chosen at runtime).
set(GFSK_DFU_TARGET 0 CACHE STRING "Enable GFSK radio DFU")
if (GFSK_DFU_TARGET STREQUAL "1")
  add_compile_definitions(GFSK_DFU_TARGET=1)
endif ()
set(GFSK_DFU_PROXY 0 CACHE STRING "Build the GDFU Proxy bootloader")
if (GFSK_DFU_PROXY STREQUAL "1")
  add_compile_definitions(GFSK_DFU_PROXY=1)
endif ()
