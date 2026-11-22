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

## Raspberry Pi link (display, speaker, LED strip, debug)

The `pilink` task (`Application/Src/pi_task.cpp`) connects the robot to the Raspberry Pi over the one USB
cable (CH340 on USART2, 2 Mbaud). The Pi renders and streams; the MCU only moves bytes with DMA:

* WS2812 display 32×16 (PA1): frames from the Pi, shown as they are (`ShowRaw`). The MCU has no matrix,
  font or text code at all: layout, text, images and video are rendered on the Pi and streamed.
* Buzzer / speaker (PB8, TIM4_CH3 PWM): 36 kHz 8-bit audio from the Pi. A startup sound plays at every MCU boot.
* LED strip around the car (PA0, 100 LEDs): effects rendered on the MCU (`strip_effects.cpp`), configured by the Pi.
* Input voltage (PA4, `Modules/power_monitor`): state, voltage and events reported to the Pi.
* Debug channel for the web page (`Modules/debug`): `Debug::Watch("name", &var)` streams a variable,
  `Debug::Log(...)` sends a log line, task stacks and CPU use are reported every 2 s.

On the Pi side only (no firmware involved): the dashboard at `http://10.42.0.1:8765/` with an operator page
(USB camera on the Pi, clamp, arm, match clock and score) and a monitor page (score calculator for the
competition rules, robot health, statistics), and the clamp state drawn in the display's top-left corner.

Wire protocol: `Modules/pi_link/pi_link_protocol.h`, mirrored in `pi/erlink/protocol.py`. Pi software, API and
deployment: [`pi/README.md`](pi/README.md).

Hardware resources (all programmed by the drivers, CubeMX knows only the peripherals):

| Resource | Use | IRQ priority |
|---|---|---|
| DMA1_Channel1 (TIM4_CH1 request) | audio samples → TIM4_CCR3 (PB8) | 0 (restart within one 28 µs sample) |
| DMA1_Channel2 (TIM2_UP request) | WS2812 matrix → TIM2_CCR2 (PA1) | 1 (refill within 120 µs) |
| DMA1_Channel5 (TIM2_CH1 request) | WS2812 strip → TIM2_CCR1 (PA0) | 1 |
| DMA1_Channel6 / 7 | USART2 RX / TX (Pi) | 6 |
| USART2 IRQ | pended by software only (stream credit) | 6 |
| SysTick | + one PA4 ADC conversion per ms | 15 |

Do not start the CubeMX DMA of USART1_RX (Channel 5) or I2C1_RX (Channel 7). None of the IRQs above calls FreeRTOS;
priorities 0 / 1 are above `configMAX_SYSCALL_INTERRUPT_PRIORITY` on purpose (hard deadlines).

System changes made for it:

* **72 MHz** core clock (was 36 MHz: AHB /2). USART2 needs PCLK1 = 36 MHz for 2 Mbaud, and the F103 gets twice the
  CPU. CAN keeps 1 Mbps and its sample point (prescaler 1 → 2), ADC clock 12 MHz (/6). All in the `.ioc` too.
* **RAM**: the 5.5 KB A/B stream buffer fits because SEGGER SystemView is off (`os/diagnostic_config.h`,
  ~4 KB), the FreeRTOS timer task is off (`configUSE_TIMERS 0`, no software timers were used, ~1.3 KB), there is no
  heap (dynamic allocation is not allowed anyway; `exit` / `operator delete` / `__aeabi_atexit` are stubbed so newlib's
  stdio and malloc stay out), and the display has no pixel buffer (Adafruit GFX and the MCU matrix layer are gone).
  RAM use: 94 %. The TASKS telemetry on the web page shows every task's minimum free stack: most 1 KB stacks can
  probably shrink, which is where the next RAM comes from.
* Per-task CPU time: `configGENERATE_RUN_TIME_STATS` on the DWT cycle counter.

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
