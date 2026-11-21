cmake_minimum_required(VERSION 3.22)

#
# This file is generated only once,
# and is not re-generated if converter is called multiple times.
#
# User is free to modify the file as much as necessary
#

# Setup compiler settings
set(CMAKE_C_STANDARD 11)
set(CMAKE_C_STANDARD_REQUIRED ON)
set(CMAKE_C_EXTENSIONS ON)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS ON)


# Define the build type
if(NOT CMAKE_BUILD_TYPE)
    set(CMAKE_BUILD_TYPE "Debug")
endif()

# Set the project name
set(CMAKE_PROJECT_NAME RM2027-Template-F103)

# Enable compile command to ease indexing with e.g. clangd
set(CMAKE_EXPORT_COMPILE_COMMANDS TRUE)

# Core project settings
project(${CMAKE_PROJECT_NAME})
message("Build type: " ${CMAKE_BUILD_TYPE})

# Enable CMake support for ASM and C languages
enable_language(C CXX ASM)

include(CompileOptions.cmake)

# Create an executable object type
add_executable(${CMAKE_PROJECT_NAME})

# Add STM32CubeMX generated sources
add_subdirectory(cmake/stm32cubemx)
add_subdirectory(os)

# Link directories setup
target_link_directories(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined library search paths
)

# Add sources to executable
file(GLOB_RECURSE PROJECT_CPP_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/Application/Src/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/Modules/*.cpp"
)
# Adafruit GFX (Modules/ws2812_gfx) is not built: the matrix shows frames rendered on the Raspberry Pi,
# and the library pulls in malloc(). Drop this filter (and the one in the Makefile) to draw on the MCU.
list(FILTER PROJECT_CPP_SOURCES EXCLUDE REGEX "/Modules/ws2812_gfx/")

target_sources(${CMAKE_PROJECT_NAME} PRIVATE ${PROJECT_CPP_SOURCES})

# Add include paths
target_include_directories(${CMAKE_PROJECT_NAME} PRIVATE
    Modules
    Application/Inc
    Modules/arduino_compat
    Modules/ws2812_gfx
    ExLib/Adafruit-GFX-Library-1.13.0
)

# Add project symbols (macros)
target_compile_definitions(${CMAKE_PROJECT_NAME} PRIVATE
    # Add user defined symbols
    # WS2812 DMA IRQs are forwarded from stm32f1xx_it.c (shared with CubeMX handlers)
    WS2812_OWN_DMA1_CH5_IRQ=0
    WS2812_OWN_DMA1_CH7_IRQ=0
    WS2812_DMA_IRQ_PRIORITY=1U  # the Pi link audio DMA IRQ (0) must preempt the LED refill
    ARDUINO=100  # Arduino >= 1.0 API for Adafruit GFX (shim in Modules/arduino_compat)
)

# Remove wrong libob.a library dependency when using cpp files
list(REMOVE_ITEM CMAKE_C_IMPLICIT_LINK_LIBRARIES ob)

# Add linked libraries
target_link_libraries(${CMAKE_PROJECT_NAME}
    stm32cubemx
    rm_os

    # Add user defined libraries
)
