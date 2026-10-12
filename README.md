# RM2027-Template-F103

This repository provides a template project for the F103 Internal Board.

It includes basic LED blinking functionality.

## Application Code

User-owned application code should be placed under `application/`.
CubeMX-generated code remains under `Core/`, while RTOS integration and diagnostics remain under `os/`.

C++ source files directly under `application/` and `os/` are collected automatically
with `wildcard`. Add C source files to `C_SOURCES` in the root `Makefile`.

## Code Style

Use the repository's [`.clang-format`](.clang-format) configuration to format and keep user-owned code consistent.
Apply it to code under `application/`, but do not reformat CubeMX-generated or third-party sources.

## Memory Allocation

Dynamic memory allocation is not allowed.
User code must not use `malloc`, `calloc`, `realloc`, `free`, or the C++ `new` and `delete` operators.
Use static storage, fixed-size buffers, and statically allocated RTOS objects instead.

## OS

The `os/` directory contains the RTOS, diagnostic utilities, and their configuration.

**See [`os/README.md`](os/README.md) for details.**

## Build

The project builds with GNU Make 3.81 or newer and the Arm GNU Toolchain.
Put `make` (or `mingw32-make`), `arm-none-eabi-gcc`, `arm-none-eabi-g++`,
`arm-none-eabi-objcopy`, and `arm-none-eabi-size` on `PATH`.
Windows builds use the native GNU Make executable and Windows `cmd.exe` built-ins;
MSYS2, Bash, awk, Python, CMake, and Ninja are not required.

Run commands from the project directory containing `Makefile`:

```powershell
make -j4
make size
make clean
```

If your Windows executable is named `mingw32-make.exe`, replace `make` with
`mingw32-make` in these commands. PowerShell can be used directly.
On macOS, the system GNU Make 3.81 is supported.
If the toolchain is not on `PATH`, pass its bin directory, including quotes for spaces:

```powershell
make -j4 "GCC_PATH=C:/Program Files/Arm GNU Toolchain/bin"
```

The project uses one build configuration: `-Og` optimization with
`-g3 -gdwarf-4` debug information.

All build outputs are written directly to `build/`, with no configuration subdirectories.
`make clean` removes `build/`.

SystemView is selected automatically from `RM_ENABLE_SYSTEMVIEW` in
`os/diagnostic_config.h`, without an external text-processing command.

## CubeMX Regeneration

The `.ioc` selects the Makefile toolchain. Back up the project-owned `Makefile`
before generating code, then restore it: CubeMX may replace it with its generated
Makefile, which does not include the project's C++ application and RTOS integration.
Update the source lists to match the peripherals enabled in CubeMX; disabled
peripheral source files must not remain in the build list.

## Compiler Options

Project-wide optimization, debug information, warning, C++ policy, and linker
reporting options are defined in `Makefile`.
