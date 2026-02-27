# == DO NOT EDIT THE FOLLOWING LINES for the Raspberry Pi Pico VS Code Extension to work ==
if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(sdkVersion 2.2.0)
set(toolchainVersion 14_2_Rel1)
set(picotoolVersion 2.2.0-a4)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================
cmake_minimum_required(VERSION 3.13)

set(CMAKE_C_STANDARD 11)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_EXPORT_COMPILE_COMMANDS ON)

if(WIN32)
    set(USERHOME $ENV{USERPROFILE})
else()
    set(USERHOME $ENV{HOME})
endif()
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()

set(PICO_BOARD pico_w CACHE STRING "Board type")

include(pico_sdk_import.cmake)
# Importar FreeRTOS (ajuste o caminho se necessário)
include(${CMAKE_CURRENT_SOURCE_DIR}/lib/FreeRTOS-Kernel/portable/ThirdParty/GCC/RP2040/FreeRTOS_Kernel_import.cmake)

project(projetofinal C CXX ASM)

pico_sdk_init()

# Lista dos arquivos do display
set(DISPLAY_SOURCES
    ${CMAKE_CURRENT_LIST_DIR}/src/drivers/display/ssd1306.c
    ${CMAKE_CURRENT_LIST_DIR}/src/drivers/display/ssd1306_conf.h
    ${CMAKE_CURRENT_LIST_DIR}/src/drivers/display/ssd1306_fonts.c
    ${CMAKE_CURRENT_LIST_DIR}/src/drivers/display/ssd1306_bitmaps.c
)

include(DS18B20pio.cmake)

# Fontes do projeto (binário principal + driver do display)
set(PROJECT_SOURCES
    projetofinal.cpp
    ${DISPLAY_SOURCES}
)

add_executable(projetofinal ${PROJECT_SOURCES})

pico_set_program_name(projetofinal "projetofinal")
pico_set_program_version(projetofinal "0.1")

pico_enable_stdio_uart(projetofinal 0)
pico_enable_stdio_usb(projetofinal 1)
# pico_add_extra_outputs(rp2040-freertos-template)

# Includes
target_include_directories(projetofinal PRIVATE
        ${CMAKE_CURRENT_LIST_DIR}
        ${PICO_SDK_PATH}/src/rp2_common/pico_lwip/arch
)

# Bibliotecas
target_link_libraries(projetofinal
    pico_stdlib
    FreeRTOS-Kernel
    FreeRTOS-Kernel-Heap4
    ds18b20pio 
    hardware_gpio 
    hardware_pio 
    hardware_adc 
    hardware_i2c
    pico_cyw43_arch_lwip_sys_freertos
)

pico_add_extra_outputs(projetofinal)
