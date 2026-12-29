cmake_minimum_required(VERSION 3.13)

# Pull in the Pico SDK (set PICO_SDK_PATH or pass -DPICO_SDK_FETCH_FROM_GIT=on)
include(pico_sdk_import.cmake)

project(usb2clovercon VERSION 1.0.0 LANGUAGES C CXX ASM)
set(CMAKE_C_STANDARD 11)

pico_sdk_init()

add_executable(usb2clovercon
    src/main.c
    src/classic_slave.c
    src/mapping.c
    src/hid_gamepad.c
    src/hid_parser.c
    src/xinput_host.c
)

target_include_directories(usb2clovercon PRIVATE ${CMAKE_CURRENT_LIST_DIR}/src)

target_link_libraries(usb2clovercon
    pico_stdlib
    pico_multicore
    pico_i2c_slave
    hardware_i2c
    hardware_sync
    tinyusb_host
)

# The native USB port is used as the USB *host*, so debug output goes to UART0 (GP0 TX / GP1 RX).
pico_enable_stdio_usb(usb2clovercon 0)
pico_enable_stdio_uart(usb2clovercon 1)

# Pico W / Pico 2 W: the on-board LED is driven through the CYW43 wireless chip
if (PICO_CYW43_SUPPORTED)
    target_link_libraries(usb2clovercon pico_cyw43_arch_none)
    target_compile_definitions(usb2clovercon PRIVATE USE_CYW43_LED=1)
endif()

target_compile_options(usb2clovercon PRIVATE -Wall -Wextra -Wno-unused-parameter)

# Version shown in the boot log and by `picotool info`. CI passes the git tag (e.g. 1.0.0 from v1.0.0).
set(USB2CLOVERCON_VERSION "${PROJECT_VERSION}" CACHE STRING "Firmware version string")
target_compile_definitions(usb2clovercon PRIVATE USB2CLOVERCON_VERSION="${USB2CLOVERCON_VERSION}")
pico_set_program_name(usb2clovercon "USB2CLOVERCON")
pico_set_program_version(usb2clovercon "${USB2CLOVERCON_VERSION}")

pico_add_extra_outputs(usb2clovercon)
