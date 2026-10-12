# RM2027-Template-F103

This repository provides a template project for the F103 Internal Board.

It includes basic LED blinking functionality.

## Application Code

User-owned application code should be placed under `application/`.
CubeMX-generated code remains under `Core/`, while RTOS integration and diagnostics remain under `os/`.

Add new application source files to the `target_sources()` list in the root
`CMakeLists.txt` and the matching source list in `Makefile` when necessary.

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

## Build Presets

The project provides the following CMake presets:

| Preset | Optimization | Debug information |
| --- | --- | --- |
| `Debug` | `-Og` | `-g3 -gdwarf-4` |
| `Release` | `-O3` | `-g3 -gdwarf-4` |

Configure and build a preset with:

```powershell
cmake --preset Debug
cmake --build --preset Debug -j
```

Replace `Debug` with `Release` to build the Release configuration.

## Makefile Build

GNU Make can be used as an alternative to CMake. The Arm GNU Toolchain
(`arm-none-eabi-gcc`) must be available on `PATH`.

```sh
make -j
```

The default configuration is Debug. Build the Release configuration with:

```sh
make -j BUILD=Release
```

ELF, BIN, HEX, and MAP outputs are written to `build/make/<configuration>/`.
Run `make clean` to remove Makefile build outputs. The CMake build directories
are not affected.

## Compiler Options

Project-wide optimization, debug information, warning, C++ policy, and linker reporting options are defined in `CompileOptions.cmake`.
