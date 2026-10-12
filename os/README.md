# Operating System

This directory contains the FreeRTOS integration, project-owned RTOS configuration, diagnostic hooks, and optional SEGGER SystemView support.

## Directory Contents

| Path | Purpose |
| --- | --- |
| `CMakeLists.txt` | Builds the FreeRTOS port, OS integration, diagnostics, and optional SystemView sources. |
| `FreeRTOSConfig.h` | Defines the FreeRTOS kernel features, task priorities, tick rate, static allocation, hooks, and interrupt priority limits, and `configASSERT`. |
| `diagnostic_config.h` | Defines diagnostic hooks, the debug-break switch, and the SystemView switch. |
| `os_port.h` | Maps the FreeRTOS port exception handlers to their CMSIS names. |
| `os_entry.cpp` | Starts SystemView, calls the application entry point, starts the scheduler, and provides static memory for the idle and timer tasks. |
| `diagnostic_hook.c` | Implements the stack-overflow, task-return, allocation-failure, and pure-virtual-call diagnostic handlers. |
| `FreeRTOS-Kernel/` | Upstream FreeRTOS kernel Git submodule. Do not place project-specific code or configuration in this directory. |
| `SystemView/` | SEGGER SystemView and RTT sources together with the FreeRTOS tracing integration. |

## SystemView

SystemView is controlled only by `RM_ENABLE_SYSTEMVIEW` in `diagnostic_config.h`:

```c
#define RM_ENABLE_SYSTEMVIEW 1
```

Set the value to `1` to compile and enable SystemView, or `0` to remove the SystemView sources and FreeRTOS trace hooks from the build:

```c
#define RM_ENABLE_SYSTEMVIEW 0
```

## Assertions and Diagnostics

Diagnostic behavior is configured in `diagnostic_config.h`.

| Macro | Behavior |
| --- | --- |
| `RM_DEBUG_BREAK()` | Executes `BKPT` when a debugger is connected. It does nothing without a debugger. |
| `RM_DEBUG_ASSERT(condition)` | Calls `RM_DEBUG_BREAK()` when the condition is false. |
| `RM_ASSERT(condition)` | Uses the configured assertion policy when the condition is false. |

`RM_DEBUG_BREAK()` and `RM_DEBUG_ASSERT()` are controlled together:

```c
#define RM_ENABLE_DEBUG_BREAK 1
```

Set this to `0` to compile both macros out.
In that configuration, the condition passed to `RM_DEBUG_ASSERT()` is not evaluated, so assertion expressions must not contain required side effects.

The `RM_ASSERT()` failure policy is selected independently:

```c
#define RM_ASSERT_MODE RM_ASSERT_MODE_HALT
// or
#define RM_ASSERT_MODE RM_ASSERT_MODE_BREAK
```

`RM_ASSERT_MODE_HALT` records `__FILE__` and `__LINE__`, disables interrupts, executes `BKPT` when a debugger is connected, and then remains in an infinite loop.

`RM_ASSERT_MODE_BREAK` evaluates the condition and executes `BKPT` when a debugger is connected, then allows execution to continue.
It remains active when `RM_ENABLE_DEBUG_BREAK` is `0`.

Neither assertion mode is disabled by `RM_ENABLE_DEBUG_BREAK`.

FreeRTOS maps its kernel assertion macro to the same project policy:

```c
#define configASSERT(x) RM_ASSERT(x)
```

**In halt mode, inspect `g_assert_info.file` and `g_assert_info.line` in the debugger to find the failed assertion.**

Fatal handlers implemented in `diagnostic_hook.c` always stop the system.

## Memory Allocation

Dynamic memory allocation is not allowed.
FreeRTOS dynamic allocation is disabled; create tasks, queues, timers, semaphores, and other kernel objects with their static-allocation APIs and caller-owned storage.
Do not use `malloc`, `calloc`, `realloc`, `free`, or the C++ `new` and `delete` operators.
