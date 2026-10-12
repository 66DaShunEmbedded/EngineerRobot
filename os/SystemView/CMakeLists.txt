cmake_minimum_required(VERSION 3.22)

add_library(systemview OBJECT
    FreeRTOS/Config/Cortex-M/SEGGER_SYSVIEW_Config_FreeRTOS.c
    FreeRTOS/SEGGER_SYSVIEW_FreeRTOS.c
    SEGGER/Syscalls/SEGGER_RTT_Syscalls_GCC.c
    SEGGER/SEGGER_RTT_printf.c
    SEGGER/SEGGER_RTT.c
    SEGGER/SEGGER_SYSVIEW.c
    SEGGER/SEGGER_RTT_ASM_ARMv7M.s
)

target_include_directories(systemview PUBLIC
    Config
    FreeRTOS
    SEGGER
)

target_link_libraries(systemview PUBLIC
    stm32cubemx
    freertos_kernel
    freertos_config
)
