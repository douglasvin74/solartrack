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
set(sdkVersion 2.1.0)
set(toolchainVersion 13_3_Rel1)
set(picotoolVersion 2.1.0)
set(picoVscode ${USERHOME}/.pico-sdk/cmake/pico-vscode.cmake)
if (EXISTS ${picoVscode})
    include(${picoVscode})
endif()
# ====================================================================================

set(PICO_BOARD pico_w CACHE STRING "Board type")

# Pull in Raspberry Pi Pico SDK (must be before project)
include(pico_sdk_import.cmake)

# Caminho do kernel do FreeRTOS: vem da variavel de ambiente
# FREERTOS_KERNEL_PATH, ou pode ser passado com -DFREERTOS_KERNEL_PATH=...
if(NOT FREERTOS_KERNEL_PATH)
    if(DEFINED ENV{FREERTOS_KERNEL_PATH})
        set(FREERTOS_KERNEL_PATH $ENV{FREERTOS_KERNEL_PATH})
    else()
        message(FATAL_ERROR
            "FREERTOS_KERNEL_PATH nao definido. Aponte para a pasta FreeRTOS-Kernel, "
            "via variavel de ambiente ou -DFREERTOS_KERNEL_PATH=/caminho/para/FreeRTOS-Kernel")
    endif()
endif()

include("${FREERTOS_KERNEL_PATH}/portable/ThirdParty/GCC/RP2040/FreeRTOS_Kernel_import.cmake")

project(solartrack C CXX ASM)

# Initialise the Raspberry Pi Pico SDK
pico_sdk_init()

# ============================================================
# Executável único: solartrack
# ============================================================
add_executable(solartrack
    solartrack.c
    lib/BH1750/bh1750.c
    lib/SSD1306/ssd1306.c
)

pico_set_program_name(solartrack "solartrack")
pico_set_program_version(solartrack "0.1")

# Saída pelo USB (UART desabilitado)
pico_enable_stdio_uart(solartrack 0)
pico_enable_stdio_usb(solartrack 1)

target_link_libraries(solartrack
    pico_stdlib
    hardware_pwm
    hardware_adc
    hardware_i2c
    pico_cyw43_arch_lwip_poll
    pico_stdlib FreeRTOS-Kernel FreeRTOS-Kernel-Heap4


)

target_include_directories(solartrack PRIVATE
    ${CMAKE_CURRENT_LIST_DIR}
    ${CMAKE_CURRENT_LIST_DIR}/lib/BH1750
    ${CMAKE_CURRENT_LIST_DIR}/lib/SSD1306
)

pico_add_extra_outputs(solartrack)
