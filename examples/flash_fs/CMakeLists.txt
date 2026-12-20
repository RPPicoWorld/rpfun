# Generated Cmake Pico project file

cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.3.1)
set(toolchainVersion RISCV_PICO_2_3_1_0)
set(picotoolVersion 2.3.1)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================

set(PICO_PLATFORM rp2350-riscv)
set(PICO_BOARD_HEADER_DIRS "${CMAKE_SOURCE_DIR}/boards/include" CACHE STRING "Extra board header dirs")
set(PICO_BOARD sl_mcu_rp2350 CACHE STRING "Board type")

include(pico_sdk_import.cmake)

project(main C CXX ASM)

pico_sdk_init()

add_executable(main
    main.c
    lfs_port.c
    littlefs/lfs.c
    littlefs/lfs_util.c
)

# Clock and core voltage, stock RP2350 by default; overclock with e.g. -DSYS_CLOCK_KHZ=320000 -DCORE_VOLTAGE=VREG_VOLTAGE_1_30 or -DSYS_CLOCK_KHZ=540000 -DCORE_VOLTAGE=VREG_VOLTAGE_1_60
set(SYS_CLOCK_KHZ 150000 CACHE STRING "System clock in kHz")
set(CORE_VOLTAGE VREG_VOLTAGE_1_10 CACHE STRING "Core voltage (vreg_voltage enum name)")
target_compile_definitions(main PRIVATE
    SYS_CLOCK_KHZ=${SYS_CLOCK_KHZ}
    CORE_VOLTAGE=${CORE_VOLTAGE}
)

# Both cores use the filesystem, so build LittleFS with the lock/unlock callbacks (see lfs_port.c)
target_compile_definitions(main PRIVATE LFS_THREADSAFE)

# Flash layout: the program gets the first 1 MB, the filesystem the rest of the flash. The flash size
# comes from the board header (pico_board_cmake_set_default(PICO_FLASH_SIZE_BYTES, ...)), so the
# filesystem is 1 MB on the 2 MB RP2354 and 15 MB on the 16 MB RP2350 board.
set(FLASH_PROGRAM_SIZE 1048576)
math(EXPR FLASH_SIZE "${PICO_FLASH_SIZE_BYTES}")
math(EXPR FLASH_FS_SIZE "${FLASH_SIZE} - ${FLASH_PROGRAM_SIZE}")
math(EXPR FLASH_FS_ADDR "0x10000000 + ${FLASH_PROGRAM_SIZE}" OUTPUT_FORMAT HEXADECIMAL)
if(FLASH_FS_SIZE LESS_EQUAL 0)
    message(FATAL_ERROR "No room for the filesystem: flash is ${FLASH_SIZE} bytes, the program takes ${FLASH_PROGRAM_SIZE}")
endif()
message(STATUS "Flash ${FLASH_SIZE} bytes: program ${FLASH_PROGRAM_SIZE}, filesystem ${FLASH_FS_SIZE} at ${FLASH_FS_ADDR}")

configure_file(${CMAKE_CURRENT_SOURCE_DIR}/linker_overrides/memory_flash.incl.in ${CMAKE_CURRENT_BINARY_DIR}/linker_overrides/memory_flash.incl @ONLY)
pico_add_linker_script_override_path(main "${CMAKE_CURRENT_BINARY_DIR}/linker_overrides")

get_filename_component(TOOLCHAIN_BIN_DIR ${CMAKE_C_COMPILER} DIRECTORY)
find_program(CMAKE_SIZE_UTIL arm-none-eabi-size HINTS ${TOOLCHAIN_BIN_DIR})

add_custom_command(TARGET main POST_BUILD
    COMMAND ${CMAKE_SIZE_UTIL} $<TARGET_FILE:main>
)

target_compile_options(main PRIVATE
    -Og
    -ffunction-sections 
    -fdata-sections
    -falign-functions=4
    -falign-loops=4
)

target_include_directories(main PRIVATE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/littlefs
    ${CMAKE_CURRENT_BINARY_DIR}
)

target_link_libraries(main 
    pico_stdlib
    pico_multicore
    pico_rand
    hardware_dma
    hardware_clocks
    hardware_flash
)

pico_enable_stdio_uart(main 1)

# --------------------------------------------------------------------
# BUILD LITTLEFS BINARY 
# --------------------------------------------------------------------
find_program(MKLITTLEFS_EXEC mklittlefs)

if(MKLITTLEFS_EXEC)
    set(FS_DIR "${CMAKE_CURRENT_SOURCE_DIR}/fs_root")
    set(FS_BIN "${CMAKE_CURRENT_BINARY_DIR}/littlefs.bin")

    file(GLOB_RECURSE FS_FILES "${FS_DIR}/*")

    add_custom_command(
        OUTPUT ${FS_BIN}
        COMMAND ${MKLITTLEFS_EXEC} -c ${FS_DIR} -b 4096 -p 256 -s ${FLASH_FS_SIZE} ${FS_BIN}
        DEPENDS ${FS_FILES}
        COMMENT "Generating standard LittleFS binary..."
    )

    add_custom_target(generate_littlefs ALL DEPENDS ${FS_BIN})
else()
    message(WARNING "mklittlefs executable not found.")
endif()

pico_add_extra_outputs(main)

# --------------------------------------------------------------------
# OPENOCD FLASH TARGETS (USING PICO SDK INSTALL)
# --------------------------------------------------------------------

if(DEFINED ENV{PICO_OPENOCD_PATH})
    set(OPENOCD_BIN "$ENV{PICO_OPENOCD_PATH}/bin/openocd")
    set(OPENOCD_SCRIPTS "$ENV{PICO_OPENOCD_PATH}/scripts")
else()
    set(OPENOCD_BIN "${USERHOME}/.pico-sdk/openocd/0.12.0+dev/openocd")
    
    if(EXISTS "${USERHOME}/.pico-sdk/openocd/0.12.0+dev/scripts")
        set(OPENOCD_SCRIPTS "${USERHOME}/.pico-sdk/openocd/0.12.0+dev/scripts")
    else()
        set(OPENOCD_SCRIPTS "${USERHOME}/.pico-sdk/openocd/0.12.0+pico/scripts")
    endif()
endif()

if(NOT EXISTS ${OPENOCD_BIN})
    find_program(OPENOCD_BIN openocd)
    set(OPENOCD_SCRIPTS "")
endif()

if(OPENOCD_SCRIPTS AND EXISTS ${OPENOCD_SCRIPTS})
    set(OPENOCD_SEARCH_ARGS -s ${OPENOCD_SCRIPTS})
else()
    set(OPENOCD_SEARCH_ARGS "")
endif()

# Rescue reset first: resets the whole chip and leaves Arm core 0 halted in the bootrom whatever
# image is in flash. Without it, programming through rp2350.cfg fails while a RISC-V image is running
# (the Arm cores are switched off). Same as the "Rescue Reset" dependency of the VS Code Flash task.
set(OPENOCD_RESCUE_ARGS ${OPENOCD_SEARCH_ARGS}
    -f interface/cmsis-dap.cfg
    -c "adapter speed 5000"
    -f target/rp2350-rescue.cfg
    -c "reset halt"
    -c "exit"
)

# Flash Filesystem Only via OpenOCD
add_custom_target(flash_fs
    COMMAND ${OPENOCD_BIN} ${OPENOCD_RESCUE_ARGS}
    COMMAND ${OPENOCD_BIN} ${OPENOCD_SEARCH_ARGS}
        -f interface/cmsis-dap.cfg
        -c "adapter speed 5000"
        -f target/rp2350.cfg
        -c "program ${FS_BIN} ${FLASH_FS_ADDR} verify reset exit"
    DEPENDS generate_littlefs
    COMMENT "Flashing littlefs.bin to ${FLASH_FS_ADDR} via OpenOCD..."
)

# Flash Main Firmware Only via OpenOCD
add_custom_target(flash_main
    COMMAND ${OPENOCD_BIN} ${OPENOCD_RESCUE_ARGS}
    COMMAND ${OPENOCD_BIN} ${OPENOCD_SEARCH_ARGS}
        -f interface/cmsis-dap.cfg
        -c "adapter speed 5000"
        -f target/rp2350.cfg
        -c "program $<TARGET_FILE:main> verify reset exit"
    DEPENDS main
    COMMENT "Flashing main.elf via OpenOCD..."
)

# Flash Everything (Main Firmware + LittleFS) via OpenOCD - with 16 MB this takes a while
add_custom_target(flash
    COMMAND ${OPENOCD_BIN} ${OPENOCD_RESCUE_ARGS}
    COMMAND ${OPENOCD_BIN} ${OPENOCD_SEARCH_ARGS}
        -f interface/cmsis-dap.cfg
        -c "adapter speed 5000"
        -f target/rp2350.cfg
        -c "program $<TARGET_FILE:main> verify"
        -c "program ${FS_BIN} ${FLASH_FS_ADDR} verify reset exit"
    DEPENDS main generate_littlefs
    COMMENT "Flashing main.elf + littlefs.bin via OpenOCD..."
)