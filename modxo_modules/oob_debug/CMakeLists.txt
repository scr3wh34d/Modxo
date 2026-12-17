# NOTE: usb_descriptors.c is NOT in this static lib. Static archives only
# pull .o files that resolve undefined symbols; pico_stdio_usb already
# provides tud_descriptor_* so the linker never extracted our dual-CDC
# descriptors (device kept enumerating as stock "Pico" / single CDC).
# The main executable lists usb_descriptors.c in target_sources instead.
add_library(oob_debug STATIC
    ${CMAKE_CURRENT_LIST_DIR}/smbus_bb.c
    ${CMAKE_CURRENT_LIST_DIR}/heartbeat.c
    ${CMAKE_CURRENT_LIST_DIR}/post_capture.c
    ${CMAKE_CURRENT_LIST_DIR}/lpc_analyzer.c
    ${CMAKE_CURRENT_LIST_DIR}/lpc_tap.c
    ${CMAKE_CURRENT_LIST_DIR}/oob_protocol.c
    ${CMAKE_CURRENT_LIST_DIR}/oob_control.c
)

configure_file(${CMAKE_CURRENT_LIST_DIR}/lpc_tap.pio.in temp/lpc_tap.pio @ONLY)
pico_generate_pio_header(oob_debug ${CMAKE_CURRENT_BINARY_DIR}/temp/lpc_tap.pio)

# Our tusb_config.h (CFG_TUD_CDC=2) must win over pico_stdio_usb's copy.
# superio/include: oob_protocol reports COM1 drop counters via uart_16550 accessors.
target_include_directories(oob_debug PUBLIC
    ${CMAKE_CURRENT_LIST_DIR}/include
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_BINARY_DIR}
)
target_include_directories(oob_debug PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../superio/include
)

target_compile_definitions(oob_debug PUBLIC
    PICO_STDIO_USB_USE_DEFAULT_DESCRIPTORS=0
    PICO_STDIO_USB_ENABLE_RESET_VIA_BAUD_RATE=0
    MODXO_OOB_DEBUG=1
)

pico_enable_stdio_usb(oob_debug 1)
pico_enable_stdio_uart(oob_debug 0)

# Prefer unmarked TinyUSB (same as pico_stdio_usb) to avoid LIB_TINYUSB_DEVICE
# quirks; still need the device stack for descriptors/CDC APIs.
target_link_libraries(oob_debug PUBLIC
    modxo
    ws2812
    pico_stdlib
    pico_unique_id
    pico_stdio_usb
    hardware_gpio
    hardware_timer
    hardware_pio
    hardware_dma
)

# Force dual-CDC on every translation unit that pulls TinyUSB via this target.
target_compile_definitions(oob_debug PUBLIC CFG_TUD_CDC=2)
