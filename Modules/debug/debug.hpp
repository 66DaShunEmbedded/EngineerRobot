/*
 * Debug channel to the Raspberry Pi (for the web page), over the Pi link (pi_link_protocol.h).
 *
 *   Debug::Watch("arm.pitch", &arm.pitch);                   // sampled + sent every period (default 100 ms)
 *   Debug::Log(Debug::Level::Warn, "dm4310 fault", state);   // -> "dm4310 fault 8"
 *
 * Watch: up to kMaxVars variables of at most 32 bit (integers, enums, bool, float). Call it from any task
 * at any time (also before the scheduler starts). The name must stay valid forever (string literal) and
 * should be <= PL_VAR_NAME_MAX characters. The pilink task reads the values without locking: each value
 * is read atomically, but a group of variables is not one consistent snapshot. The Pi learns the names and
 * types from VAR_DESC messages, so new watches show up on the web page without changes on the Pi.
 *
 * Log: the line (<= PL_LOG_TEXT_MAX chars) is copied into a 256 byte ring with interrupts masked for a few
 * us, so it works from tasks and from any ISR. The pilink task sends it. Lines that do not fit are lost
 * and counted (INFO.logs_dropped); keep logging off the fast paths (no per-ms logs).
 */

#pragma once

#include <cstdint>
#include <type_traits>

#include "pi_link/pi_link_protocol.h"

namespace Debug
{

enum class VarType : uint8_t
{
    U8   = PL_VAR_U8,
    I8   = PL_VAR_I8,
    U16  = PL_VAR_U16,
    I16  = PL_VAR_I16,
    U32  = PL_VAR_U32,
    I32  = PL_VAR_I32,
    F32  = PL_VAR_F32,
    Bool = PL_VAR_BOOL,
};

enum class Level : uint8_t
{
    Debug = PL_LOG_DEBUG,
    Info  = PL_LOG_INFO,
    Warn  = PL_LOG_WARN,
    Error = PL_LOG_ERROR,
};

constexpr uint32_t kMaxVars = 64U;

/** Register a watch variable with an explicit type. @return false if the table is full */
bool WatchRaw(const char *name, const volatile void *ptr, VarType type);

namespace detail
{
template <typename T, bool IsEnum = std::is_enum<T>::value>
struct Underlying
{
    using type = T;
};
template <typename T>
struct Underlying<T, true>
{
    using type = typename std::underlying_type<T>::type;
};

template <typename T>
constexpr VarType TypeOf()
{
    return std::is_same<T, bool>::value             ? VarType::Bool
           : std::is_floating_point<T>::value       ? VarType::F32
           : sizeof(T) == 1U                        ? (std::is_signed<T>::value ? VarType::I8 : VarType::U8)
           : sizeof(T) == 2U                        ? (std::is_signed<T>::value ? VarType::I16 : VarType::U16)
                                                    : (std::is_signed<T>::value ? VarType::I32 : VarType::U32);
}
}  // namespace detail

/** Register a watch variable, type deduced (integers, enums, bool, float). @return false if the table is full */
template <typename T>
bool Watch(const char *name, const T *ptr)
{
    using Raw = typename std::remove_cv<T>::type;
    using U   = typename detail::Underlying<Raw>::type;
    static_assert(std::is_arithmetic<U>::value, "Debug::Watch: numbers, bools and enums only");
    static_assert(sizeof(U) <= 4U, "Debug::Watch: at most 32 bit (no double / int64_t)");
    static_assert(!std::is_floating_point<U>::value || sizeof(U) == 4U, "Debug::Watch: float only");
    return WatchRaw(name, ptr, detail::TypeOf<U>());
}

/** Queue a log line for the Pi (tasks and ISRs) */
void Log(Level level, const char *text);
/** Queue "text value" */
void Log(Level level, const char *text, int32_t value);
inline void Log(const char *text) { Log(Level::Info, text); }
inline void Log(const char *text, int32_t value) { Log(Level::Info, text, value); }

/* ---- used by the pilink task (Application/Src/pi_task.cpp) ---- */

/** Queue one message to the Pi: payload = head + data. @return false if it does not fit */
using SendFn = bool (*)(void *ctx, uint8_t type, const void *head, uint8_t head_len, const void *data,
                        uint8_t data_len);

/** PL_CMD_DEBUG from the Pi: VARS period, send the variable descriptions */
void Configure(const PlDebugConfig &cfg);
/** Send due LOG / VAR_DESC / VARS messages. @param tx_free free bytes in the link TX ring */
void Pump(SendFn send, void *ctx, uint32_t now_ms, uint32_t tx_free);

uint32_t VarCount();
/** CRC-16 over the registered names and types: changes when a variable is added */
uint16_t VarSignature();
uint32_t LogsDropped();

}  // namespace Debug
