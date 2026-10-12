include_guard(GLOBAL)

# GCC optimization levels:
#   -O0    Disable optimization; easiest source-level debugging.
#   -Og    Optimize for debugging while preserving a useful debug experience.
#   -O1    Enable basic optimization with a moderate compile-time cost.
#   -O2    Enable most optimizations without aggressive size/speed tradeoffs.
#   -O3    Enable aggressive speed optimizations; may increase code size.
#   -Os    Optimize for size while retaining most -O2 optimizations.
#   -Oz    Optimize more aggressively for size than -Os.
#   -Ofast Enable aggressive optimizations that may relax language compliance.
#
# GCC debug information options:
#   -g0       Disable debug information.
#   -g1       Emit minimal debug information.
#   -g or -g2 Emit normal debug information.
#   -g3       Emit maximum debug information, including macro definitions.
#   -ggdb     Emit debug information with GNU GDB-specific extensions.
#   -gdwarf-N Select the DWARF format version (commonly N = 2, 3, 4, or 5).
# Debug level and format can be combined; -g3 -gdwarf-4 is used here for
# detailed symbols with broad embedded-debugger compatibility.

set(DEBUG_COMPILE_OPTIONS
    -Og
    -g3
    -gdwarf-4
)

set(RELEASE_COMPILE_OPTIONS
    -O3
    -g3
    -gdwarf-4
)

add_compile_options(
    -pipe
    "$<$<CONFIG:Debug>:${DEBUG_COMPILE_OPTIONS}>"
    "$<$<CONFIG:Release>:${RELEASE_COMPILE_OPTIONS}>"
    "$<$<COMPILE_LANGUAGE:CXX>:-fno-rtti;-fno-exceptions;-fno-threadsafe-statics>"
    -Wfatal-errors
    -Wall
    -Wextra
    -Wpedantic
    -Wshadow
    -Wdouble-promotion
    -Wlogical-op
    -Wpointer-arith
    -Wmissing-field-initializers
    -Wno-unused-parameter
    -Wno-unused-const-variable
    -Wno-packed-bitfield-compat
)

add_link_options(
    LINKER:--print-memory-usage
)

set(CMAKE_COLOR_DIAGNOSTICS ON)
