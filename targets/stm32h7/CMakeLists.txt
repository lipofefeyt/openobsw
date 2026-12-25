cmake_minimum_required(VERSION 3.14)

# Build with:
#   cmake -B build_stm32h7 \
#     -DCMAKE_TOOLCHAIN_FILE=cmake/stm32h7-toolchain.cmake \
#     -DCMAKE_BUILD_TYPE=Debug
#   cmake --build build_stm32h7

project(openobsw_stm32h7 C ASM)

set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# Force usage of ARM toolchain
set(CMAKE_ASM_COMPILER arm-none-eabi-gcc)
set(CMAKE_ASM_FLAGS "-mcpu=cortex-m7 -mthumb -mfpu=fpv5-d16 -mfloat-abi=hard -x assembler-with-cpp")

set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS OFF)

# Pass -DOBSW_RENODE=ON to build a Renode-compatible ELF that skips
# system_clock_init() (stub RCC in the platform model can't satisfy
# the HSERDY/PLLRDY spin-waits).
option(OBSW_RENODE "Build for Renode emulation (skip PLL clock init)" OFF)

# ASCII trace on USART3 (FDIR 'B'/'k'/'F' markers, "# TM(s,ss)" labels).
# It shares the UART with binary wire protocol v4, so keep it OFF for any
# run with a ground tool attached.
option(OBSW_UART_ASCII_DEBUG "Interleave ASCII debug trace on USART3" OFF)

# Legacy 200 ms ST7735R re-wake from FDIR. Not needed: the blank screen it
# worked around was the active-low backlight driven the wrong way. Kept OFF
# for bench A/B only.
option(OBSW_LCD_KEEPALIVE "Periodic 200 ms LCD wake keepalive (legacy)" OFF)

# Test-only: S8 function 0x7F01 makes a chosen task block forever at its
# next heartbeat, to exercise the task watchdog (#174). Never for flight.
option(OBSW_TASK_HANG_TEST "S8 0x7F01 hangs a task (task watchdog test only)" OFF)

# LEOP autonomy: seconds in STANDBY without ground contact before the Mode
# Manager commands SAFE (0 = SAFE immediately). Initial value of the S20
# parameter standby_safe_timeout; a short value suits bench demos.
set(OBSW_STANDBY_SAFE_TIMEOUT_S "300" CACHE STRING "STANDBY->SAFE timeout [s] (0 = immediate)")
if(NOT OBSW_STANDBY_SAFE_TIMEOUT_S MATCHES "^[0-9]+$")
    message(FATAL_ERROR "OBSW_STANDBY_SAFE_TIMEOUT_S must be a non-negative integer")
endif()

find_package(Python3 REQUIRED COMPONENTS Interpreter)

# Pass -DOBSW_FREERTOS=ON to build with the FreeRTOS task architecture
# (TMTC / PUS / AOCS / FDIR tasks, static allocation only).
# When OFF the blocking superloop is used — useful for Renode smoke-tests.
option(OBSW_FREERTOS "Enable FreeRTOS task architecture" OFF)

# ── FreeRTOS (only when OBSW_FREERTOS=ON) ────────────────────────────
if(OBSW_FREERTOS)
    include(FetchContent)
    FetchContent_Declare(freertos_kernel
        GIT_REPOSITORY https://github.com/FreeRTOS/FreeRTOS-Kernel.git
        GIT_TAG        V11.1.0
        GIT_SHALLOW    TRUE
    )
    # freertos_config target provides FreeRTOSConfig.h
    add_library(freertos_config INTERFACE)
    target_include_directories(freertos_config INTERFACE
        "${OBSW_ROOT}/src/platform/stm32h7"
    )
    set(FREERTOS_PORT GCC_ARM_CM7 CACHE STRING "" FORCE)
    # No FREERTOS_HEAP — configSUPPORT_DYNAMIC_ALLOCATION=0, no heap file needed
    FetchContent_MakeAvailable(freertos_kernel)
endif()

# ── SRDB code generation ──────────────────────────────────────────────
set(SRDB_GENERATED_H "${CMAKE_BINARY_DIR}/include/obsw/srdb_generated.h")
# Regenerate when the data or the generator changes
file(GLOB SRDB_YAML_FILES CONFIGURE_DEPENDS "${OBSW_ROOT}/srdb/data/*.yaml")
file(GLOB SRDB_PY_FILES CONFIGURE_DEPENDS "${OBSW_ROOT}/srdb/obsw_srdb/*.py")
add_custom_command(
    OUTPUT  ${SRDB_GENERATED_H}
    COMMAND ${CMAKE_COMMAND} -E make_directory
            "${CMAKE_BINARY_DIR}/include/obsw"
    COMMAND ${Python3_EXECUTABLE} -m obsw_srdb.codegen
            --data-dir "${OBSW_ROOT}/srdb/data"
            --output   "${SRDB_GENERATED_H}"
    DEPENDS ${SRDB_YAML_FILES} ${SRDB_PY_FILES}
    COMMENT "Generating SRDB header"
)
add_custom_target(srdb_codegen_stm32h7 DEPENDS ${SRDB_GENERATED_H})

add_library(obsw_srdb_generated_stm32h7 INTERFACE)
add_dependencies(obsw_srdb_generated_stm32h7 srdb_codegen_stm32h7)
target_include_directories(obsw_srdb_generated_stm32h7
    INTERFACE "${CMAKE_BINARY_DIR}/include"
)

# ── OBSW core library ─────────────────────────────────────────────────
add_library(obsw_stm32h7 STATIC
    ${OBSW_ROOT}/src/ccsds/space_packet.c
    ${OBSW_ROOT}/src/ccsds/tc_frame.c
    ${OBSW_ROOT}/src/ccsds/tm_frame.c
    ${OBSW_ROOT}/src/tc/dispatcher.c
    ${OBSW_ROOT}/src/tm/store.c
    ${OBSW_ROOT}/src/pus/pus_tm.c
    ${OBSW_ROOT}/src/pus/s1.c
    ${OBSW_ROOT}/src/pus/s3.c
    ${OBSW_ROOT}/src/pus/s5.c
    ${OBSW_ROOT}/src/pus/s6.c
    ${OBSW_ROOT}/src/pus/s8.c
    ${OBSW_ROOT}/src/pus/s9.c
    ${OBSW_ROOT}/src/pus/s11.c
    ${OBSW_ROOT}/src/pus/s12.c
    ${OBSW_ROOT}/src/pus/s19.c
    ${OBSW_ROOT}/src/pus/s17.c
    ${OBSW_ROOT}/src/pus/s20.c
    ${OBSW_ROOT}/src/time/obt.c
    ${OBSW_ROOT}/src/fdir/fsm.c
    ${OBSW_ROOT}/src/fdir/standby_timer.c
    ${OBSW_ROOT}/src/fdir/task_monitor.c
    ${OBSW_ROOT}/src/ui/dashboard.c
    ${OBSW_ROOT}/src/hal/stm32h7/uart.c
    ${OBSW_ROOT}/src/hal/stm32h7/spi.c
    ${OBSW_ROOT}/src/hal/stm32h7/lcd.c
    ${OBSW_ROOT}/src/hal/stm32h7/lcd_console.c
    ${OBSW_ROOT}/src/hal/stm32h7/lcd_dash.c
    ${OBSW_ROOT}/src/hal/stm32h7/i2c.c
    ${OBSW_ROOT}/src/hal/stm32h7/qmc5883l.c
    ${OBSW_ROOT}/sim/sensor_inject.c
)

target_include_directories(obsw_stm32h7 PUBLIC
    ${OBSW_ROOT}/include
    ${OBSW_ROOT}/sim
)

target_link_libraries(obsw_stm32h7 PUBLIC obsw_srdb_generated_stm32h7)

if(OBSW_RENODE)
    target_compile_definitions(obsw_stm32h7 PUBLIC OBSW_RENODE)
endif()

if(OBSW_UART_ASCII_DEBUG)
    target_compile_definitions(obsw_stm32h7 PUBLIC OBSW_UART_ASCII_DEBUG)
endif()

target_compile_definitions(obsw_stm32h7 PUBLIC
    OBSW_STANDBY_SAFE_TIMEOUT_S=${OBSW_STANDBY_SAFE_TIMEOUT_S}U)

if(OBSW_LCD_KEEPALIVE)
    target_compile_definitions(obsw_stm32h7 PUBLIC OBSW_LCD_KEEPALIVE)
endif()

if(OBSW_TASK_HANG_TEST)
    target_compile_definitions(obsw_stm32h7 PUBLIC OBSW_TASK_HANG_TEST)
    message(WARNING "OBSW_TASK_HANG_TEST=ON: S8 0x7F01 can hang a task. Test builds only.")
endif()

if(OBSW_FREERTOS)
    target_compile_definitions(obsw_stm32h7 PUBLIC OBSW_FREERTOS)
    target_link_libraries(obsw_stm32h7 PUBLIC freertos_kernel)
    target_sources(obsw_stm32h7 PRIVATE
        ${OBSW_ROOT}/src/task/tmtc.c
        ${OBSW_ROOT}/src/task/mode.c
        ${OBSW_ROOT}/src/task/pus.c
        ${OBSW_ROOT}/src/task/aocs.c
        ${OBSW_ROOT}/src/task/fdir.c
        ${OBSW_ROOT}/src/aocs/bdot.c
        ${OBSW_ROOT}/src/aocs/adcs.c
    )
endif()

set_target_properties(obsw_stm32h7 PROPERTIES
    C_STANDARD 11
    C_STANDARD_REQUIRED ON
    C_EXTENSIONS OFF
)

# ── STM32H750 binary ──────────────────────────────────────────────────
set(LINKER_SCRIPT "${OBSW_ROOT}/src/platform/stm32h7/stm32h750.ld")

add_executable(obsw_stm32h7_elf
    ${OBSW_ROOT}/src/platform/stm32h7/startup.S
    ${OBSW_ROOT}/src/platform/stm32h7/main.c
    ${OBSW_ROOT}/src/platform/stm32h7/errno_stub.c
)

if(OBSW_FREERTOS)
    target_sources(obsw_stm32h7_elf PRIVATE
        ${OBSW_ROOT}/src/platform/stm32h7/freertos_hooks.c
    )
endif()

target_link_libraries(obsw_stm32h7_elf PRIVATE obsw_stm32h7)

target_include_directories(obsw_stm32h7_elf PRIVATE
    ${CMAKE_BINARY_DIR}/include
    ${OBSW_ROOT}/include
    ${OBSW_ROOT}/sim
)

target_link_options(obsw_stm32h7_elf PRIVATE
    -T${LINKER_SCRIPT}
    -Wl,-Map=${CMAKE_BINARY_DIR}/obsw_stm32h7.map
)

set_target_properties(obsw_stm32h7_elf PROPERTIES
    OUTPUT_NAME "obsw_stm32h7"
    SUFFIX ".elf"
)

# Generate .bin for DFU flashing
add_custom_command(TARGET obsw_stm32h7_elf POST_BUILD
    COMMAND arm-none-eabi-objcopy -O binary
            $<TARGET_FILE:obsw_stm32h7_elf>
            ${CMAKE_BINARY_DIR}/obsw_stm32h7.bin
    COMMAND arm-none-eabi-size $<TARGET_FILE:obsw_stm32h7_elf>
    COMMENT "Generating obsw_stm32h7.bin for DFU"
)

message(STATUS "STM32H750 target configured")
message(STATUS "  Flash: ${LINKER_SCRIPT}")
message(STATUS "  Flash binary: ${CMAKE_BINARY_DIR}/obsw_stm32h7.bin")
message(STATUS "  DFU: dfu-util -a 0 -s 0x08000000:leave -D build_stm32h7/obsw_stm32h7.bin")