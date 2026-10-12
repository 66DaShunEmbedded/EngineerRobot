cmake_minimum_required(VERSION 3.22)

set(RM_DIAGNOSTIC_CONFIG "${CMAKE_CURRENT_SOURCE_DIR}/diagnostic_config.h")
set_property(DIRECTORY APPEND PROPERTY CMAKE_CONFIGURE_DEPENDS
    "${RM_DIAGNOSTIC_CONFIG}")
file(STRINGS "${RM_DIAGNOSTIC_CONFIG}" RM_SYSTEMVIEW_DEFINE
    REGEX "^[ \t]*#define[ \t]+RM_ENABLE_SYSTEMVIEW[ \t]+[01][ \t]*$")

if(NOT RM_SYSTEMVIEW_DEFINE)
    message(FATAL_ERROR
        "diagnostic_config.h must define RM_ENABLE_SYSTEMVIEW as 0 or 1")
endif()

string(REGEX MATCH "[01]" RM_ENABLE_SYSTEMVIEW "${RM_SYSTEMVIEW_DEFINE}")

# Project-owned configuration consumed by the upstream FreeRTOS CMake project.
add_library(freertos_config INTERFACE)

target_include_directories(freertos_config INTERFACE
    ${CMAKE_CURRENT_SOURCE_DIR}
    ${CMAKE_CURRENT_SOURCE_DIR}/SystemView/Config
    ${CMAKE_CURRENT_SOURCE_DIR}/SystemView/FreeRTOS
    ${CMAKE_CURRENT_SOURCE_DIR}/SystemView/SEGGER
)

target_compile_definitions(freertos_config INTERFACE
    TRUE=1
    FALSE=0
    APP_NAME=${CMAKE_PROJECT_NAME}
)

target_link_libraries(freertos_config INTERFACE stm32cubemx)

# Dynamic allocation is disabled in FreeRTOSConfig.h, so FREERTOS_HEAP is
# intentionally left undefined and no heap_n.c implementation is compiled.
set(FREERTOS_PORT GCC_ARM_CM3 CACHE STRING "FreeRTOS port" FORCE)

add_subdirectory(
    ${CMAKE_CURRENT_SOURCE_DIR}/FreeRTOS-Kernel
    ${CMAKE_CURRENT_BINARY_DIR}/kernel
)

if(RM_ENABLE_SYSTEMVIEW)
    add_subdirectory(SystemView)
else()
    # Keep the public target stable for consumers when tracing is disabled.
    add_library(systemview INTERFACE)
endif()

add_library(rm_os OBJECT
    os_entry.cpp
    diagnostic_hook.c
)
target_compile_options(rm_os PRIVATE
    -Werror=return-type
)
target_link_libraries(rm_os PUBLIC
    stm32cubemx
    freertos_kernel
    freertos_config
    systemview
)

if(RM_ENABLE_SYSTEMVIEW)
    target_sources(${CMAKE_PROJECT_NAME} PRIVATE $<TARGET_OBJECTS:systemview>)
endif()
