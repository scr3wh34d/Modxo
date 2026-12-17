# Optional host-side tests (not part of the firmware build).
#   cmake -S host -B build-host && cmake --build build-host && ctest --test-dir build-host
cmake_minimum_required(VERSION 3.13)
project(modxo_host_tests C)

enable_testing()

add_executable(oob_protocol_test
    oob_protocol_test.c
    ${CMAKE_CURRENT_LIST_DIR}/../modxo_modules/oob_debug/oob_protocol.c
    ${CMAKE_CURRENT_LIST_DIR}/../modxo_modules/oob_debug/lpc_analyzer.c
    ${CMAKE_CURRENT_LIST_DIR}/../modxo_modules/oob_debug/lpc_tap.c
)

target_include_directories(oob_protocol_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../modxo_modules/oob_debug/include
)

target_compile_definitions(oob_protocol_test PRIVATE OOB_HOST_TEST=1)

add_executable(uart_16550_test
    uart_16550_test.c
    ${CMAKE_CURRENT_LIST_DIR}/../modxo_modules/superio/uart_16550_core.c
)

target_include_directories(uart_16550_test PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/../modxo_modules/superio/include
)

add_test(NAME oob_protocol_test COMMAND oob_protocol_test)
add_test(NAME uart_16550_test COMMAND uart_16550_test)
