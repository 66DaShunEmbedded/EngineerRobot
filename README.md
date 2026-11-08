# RM2027-Template-F103

This repository provides a template project for the F103 Internal Board.

It includes basic LED blinking functionality.

## Application Code

User-owned application headers and sources belong in `Application/Inc/` and
`Application/Src/`, respectively. Each C++ module has its own directory under
`Modules/`, with cross-module includes such as `pid/pid.hpp`.
CubeMX-generated code remains under `Core/`, while RTOS integration and diagnostics remain under `os/`.

Application tasks use the `MainTask` namespace, control algorithms use `Control`,
and hardware drivers use `Hardware`. The global `StartApplication()` entry point
and HAL C callbacks retain their required linkage.

The Makefile collects C++ sources from `Application/Src/`, `os/`, and module
subdirectories. CMake collects application and module C++ sources recursively.
The legacy C application sources are retained but are not part of either build;
add any C source explicitly to the relevant build file when needed.

## DM-J4310-2EC

`Hardware::DMJ4310` supports MIT, position-velocity, and velocity modes, plus enable,
disable, fault clearing and setting the zero position. Configure the motor's mode,
CAN ID, Master ID, and PMAX/VMAX/TMAX with the Damiao configuration tool first.
The three limits passed to the constructor must exactly match those configured on
the motor; they define the MIT command and feedback conversion ranges, not safety
limits. This driver supports motor CAN IDs 1–15 because feedback contains only
the low four ID bits. Motors can share a Master ID if their motor IDs differ.

```cpp
#include "dm_j4310/dm_j4310.hpp"

// Example only: replace all three limits with the motor's configured values.
Hardware::DMJ4310 joint(canbus, 1, 0, {12.5f, 30.0f, 10.0f},
                       Hardware::DMJ4310::Mode::MIT);

// After MX_CAN_Init(), register before or after canbus.init().
if (!canbus.addMotor(joint)) {
    // Handle invalid configuration, a conflicting ID, or filter failure.
}
// canbus.init();  // Call once for the bus, if not already started.
// Check each returned HAL_StatusTypeDef; HAL_OK means queued, not acknowledged.
// joint.enable();
// joint.sendMit(0.0f, 0.0f, 0.0f, 0.0f, 0.0f);
// joint.disable();
```

Send control commands periodically as required by the motor's configured
communication timeout. `update()` only updates the connection state; it does not
send commands, enable the motor, or stop it on disconnect. `connected()` reports
whether valid feedback arrived within 200 ms; `dmFeedback` contains position
(rad), velocity (rad/s), torque (N·m), state (0 disabled, 1 enabled, 8–14 fault)
and MOS/rotor temperatures (°C). A valid MIT position command with nonzero Kp
requires nonzero Kd. Out-of-range or non-finite MIT inputs, invalid configuration,
and mismatched modes return `HAL_ERROR` rather than being clipped. In
position-velocity mode the velocity argument is a nonnegative maximum speed.
`setZeroPosition()` changes the motor's stored position reference; only use it
when the mechanism is safely positioned. Test first with the mechanism unloaded
and conservative settings. Feedback is written in the CAN interrupt; coordinate
access when a consistent multi-field snapshot is needed.

The CAN controller must run at the motor's configured bitrate (1 Mbps for the
V1.1 factory setting). The existing CAN initialization is unchanged. Registering
a motor installs a dedicated standard-data-frame filter; the original DJI filter
remains active. Callers must check `addMotor()` and HAL return values.

The current `StartApplication()` starts the remote-control and chassis tasks.
The optional DM-J4310 test task is disabled by default; if selected, it enables
the motor and repeatedly sends the configured MIT target without an automatic
timeout or disable. Secure the mechanism and use appropriate safety measures
before enabling any motor test.

## Code Style

Use the repository's [`.clang-format`](.clang-format) configuration to format and keep user-owned code consistent.
Apply it to code under `Application/`, but do not reformat CubeMX-generated or third-party sources.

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

### Compilation database

To generate `compile_commands.json` for clangd, install Python 3 and run:

```powershell
python tools\generate_compile_commands.py
```

The script runs `make -n -B` to collect the complete set of compile commands
without rebuilding or cleaning. Make and the Arm compiler must be available:
Make probes the compiler even in dry-run mode. Select another Make executable or
pass Make variables when needed:

```powershell
python tools\generate_compile_commands.py --make mingw32-make --make-arg="GCC_PATH=C:/Program Files/Arm GNU Toolchain/bin"
```

To use an existing log instead, run `python tools\generate_compile_commands.py
--input make_output.txt`. The log must contain the complete output of a forced
build, not just an incremental build. The existing database is replaced only
after the input is successfully parsed.

## CubeMX Regeneration

The `.ioc` selects the Makefile toolchain. Back up the project-owned `Makefile`
before generating code, then restore it: CubeMX may replace it with its generated
Makefile, which does not include the project's C++ application and RTOS integration.
Update the source lists to match the peripherals enabled in CubeMX; disabled
peripheral source files must not remain in the build list.

## Compiler Options

Project-wide optimization, debug information, warning, C++ policy, and linker
reporting options are defined in `Makefile`.
