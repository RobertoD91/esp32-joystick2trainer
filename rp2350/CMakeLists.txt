# joystick2trainer for the Waveshare RP2350-USB-A (RP2350A, native USB-C + PIO USB-A host).
#
# Build (see rp2350/README.md):
#   cmake -S rp2350 -B rp2350/build -DPICO_SDK_PATH=/path/to/pico-sdk   (Pico SDK 2.2.0)
#   cmake --build rp2350/build
# The firmware is rp2350/build/j2t_rp2350.uf2.
#
# The hardware independent libraries in ../lib (HID parser, PID force feedback, SBUS/CPPM
# encoders, mapping, configuration) are shared with the ESP32-S3 firmware unchanged; only the
# platform layer in rp2350/src is specific to this board.
cmake_minimum_required(VERSION 3.13...3.28)

set(PICO_BOARD waveshare_rp2350_usb_a CACHE STRING "Board type")

include(pico_sdk_import.cmake)

project(j2t_rp2350 C CXX ASM)
set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)

if (PICO_SDK_VERSION_STRING VERSION_LESS "2.1.0")
    message(FATAL_ERROR "Pico SDK 2.1.0 or later is required (2.2.0 is the tested version)")
endif()

# Pico-PIO-USB: the USB host on the USB-A port (GPIO12/13) is bit-banged by PIO state
# machines. A copy of release 0.7.3 with one local safety fix is vendored in
# third_party/Pico-PIO-USB (see its NOTICE.md). It must be known before pico_sdk_init(), which
# adds the tinyusb_pico_pio_usb target. Another checkout can be used, but it must carry the fix.
set(J2T_VENDORED_PIO_USB "${CMAKE_CURRENT_LIST_DIR}/third_party/Pico-PIO-USB")
set(PICO_PIO_USB_PATH "${J2T_VENDORED_PIO_USB}" CACHE PATH
    "Pico-PIO-USB checkout (must carry the J2T_RX_BOUND fix, see third_party/Pico-PIO-USB/NOTICE.md)")
if (NOT PICO_PIO_USB_PATH)
    # Empty meant "download it" in early versions of this file (and stays cached in their build
    # directories): use the vendored copy instead.
    set(PICO_PIO_USB_PATH "${J2T_VENDORED_PIO_USB}" CACHE PATH
        "Pico-PIO-USB checkout (must carry the J2T_RX_BOUND fix, see third_party/Pico-PIO-USB/NOTICE.md)" FORCE)
endif()
if (NOT EXISTS ${PICO_PIO_USB_PATH}/src/pio_usb.c)
    message(FATAL_ERROR "PICO_PIO_USB_PATH (${PICO_PIO_USB_PATH}) does not contain src/pio_usb.c. Use the "
        "vendored copy: configure with -UPICO_PIO_USB_PATH or in a fresh build directory.")
endif()
file(READ ${PICO_PIO_USB_PATH}/src/pio_usb.c J2T_PIO_USB_C)
string(FIND "${J2T_PIO_USB_C}" "J2T_RX_BOUND" J2T_RX_BOUND_POS)
if (J2T_RX_BOUND_POS EQUAL -1)
    message(FATAL_ERROR "${PICO_PIO_USB_PATH}/src/pio_usb.c lacks the J2T_RX_BOUND receive fix "
        "(see third_party/Pico-PIO-USB/NOTICE.md). Use the vendored copy: configure with "
        "-UPICO_PIO_USB_PATH or in a fresh build directory.")
endif()
unset(J2T_PIO_USB_C)

pico_sdk_init()

if (NOT TARGET tinyusb_pico_pio_usb)
    message(FATAL_ERROR "TinyUSB PIO USB support not available (check PICO_SDK_PATH and PICO_PIO_USB_PATH)")
endif()

set(J2T_ROOT ${CMAKE_CURRENT_LIST_DIR}/..)

# Firmware version: `git describe` of the repository, like the ESP32 build.
find_package(Git QUIET)
set(J2T_VERSION "unknown")
if (GIT_FOUND)
    execute_process(COMMAND ${GIT_EXECUTABLE} describe --tags --always --dirty
        WORKING_DIRECTORY ${J2T_ROOT} OUTPUT_VARIABLE J2T_GIT_DESCRIBE
        OUTPUT_STRIP_TRAILING_WHITESPACE ERROR_QUIET RESULT_VARIABLE J2T_GIT_RESULT)
    if (J2T_GIT_RESULT EQUAL 0 AND J2T_GIT_DESCRIBE)
        set(J2T_VERSION ${J2T_GIT_DESCRIBE})
    endif()
endif()

file(GLOB J2T_LIB_SOURCES CONFIGURE_DEPENDS
    ${J2T_ROOT}/lib/hid_core/src/*.cpp
    ${J2T_ROOT}/lib/rc_core/src/*.cpp)

set(J2T_APP_SOURCES
    src/main.cpp
    src/platform.cpp
    src/app/config_store.cpp
    src/app/console.cpp
    src/app/cppm_output.cpp
    src/app/ffb.cpp
    src/app/input_hub.cpp
    src/app/sbus_output.cpp
    src/app/status_led.cpp
    src/app/supervisor.cpp
    src/app/usb_host.cpp
    src/app/usb_joystick.cpp
    src/usb_descriptors.c
    src/usb_port.c)

add_executable(j2t_rp2350 ${J2T_APP_SOURCES} ${J2T_LIB_SOURCES})

# Warnings for this project's code only (TinyUSB and Pico-PIO-USB are compiled into the
# same target through INTERFACE libraries and keep their own settings).
set_source_files_properties(${J2T_APP_SOURCES} ${J2T_LIB_SOURCES} PROPERTIES COMPILE_OPTIONS "-Wall;-Wextra")

target_include_directories(j2t_rp2350 PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}/src
    ${J2T_ROOT}/lib/hid_core/include
    ${J2T_ROOT}/lib/rc_core/include)

# Compile-time defaults (everything except the USB pins can be changed from the console).
#   SBUS on GPIO0 and CPPM on GPIO1: header pins 1 and 2. GPIO0-25 are 5 V tolerant,
#   GPIO26-29 (the ADC pins) are not, so the outputs default to the low pins.
#   Status LED: the on-board WS2812 on GPIO16.
target_compile_definitions(j2t_rp2350 PRIVATE
    J2T_SBUS_GPIO=0
    J2T_CPPM_GPIO=1
    J2T_LED_GPIO=16
    J2T_SBUS_PERIOD_US=14000
    J2T_CPPM_CHANNELS=8
    J2T_CPPM_FRAME_US=22500
    J2T_VERSION="${J2T_VERSION}"
    # The console prints from both cores; never let a stuck terminal block the USB host.
    PICO_STDIO_DEADLOCK_TIMEOUT_MS=100
    # Core 0 stack (console commands with printf plus the output interrupts): the whole 4 KB
    # scratch bank instead of the 2 KB default. Core 1 has its own 16 KB stack (main.cpp).
    PICO_STACK_SIZE=0x1000)

pico_generate_pio_header(j2t_rp2350 ${CMAKE_CURRENT_LIST_DIR}/src/pio/j2t.pio)

target_link_libraries(j2t_rp2350 PRIVATE
    pico_stdlib
    pico_multicore
    pico_unique_id
    hardware_dma
    hardware_flash
    hardware_pio
    hardware_watchdog
    tinyusb_device
    tinyusb_host
    tinyusb_pico_pio_usb)

# Run entirely from RAM: the PIO USB host has tight timing (no XIP cache misses), and flash
# writes ('save') need no pause of the other core because nothing executes from flash.
pico_set_binary_type(j2t_rp2350 copy_to_ram)

# stdio goes to the USB-C CDC console through our own driver (src/platform.cpp).
pico_enable_stdio_uart(j2t_rp2350 0)
pico_enable_stdio_usb(j2t_rp2350 0)

pico_set_program_name(j2t_rp2350 "joystick2trainer")
pico_set_program_description(j2t_rp2350 "USB HID joystick to SBUS/CPPM trainer bridge")
pico_set_program_version(j2t_rp2350 "${J2T_VERSION}")

# TinyUSB 0.18's HID host drops the result of interrupt IN transfers, so a failed transfer and
# a zero-length packet both arrive as an empty report. The wrapper in src/usb_port.c records
# the result first. hidh_xfer_cb is an internal TinyUSB symbol: if it is renamed, the link
# fails (undefined __real_hidh_xfer_cb) instead of the wrapper being silently skipped. Needs a
# build without LTO (the SDK default), where the call from usbh.c goes through the linker.
target_link_options(j2t_rp2350 PRIVATE "-Wl,--wrap=hidh_xfer_cb")

pico_add_extra_outputs(j2t_rp2350)
