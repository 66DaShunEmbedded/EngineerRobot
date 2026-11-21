#include "debug/debug.hpp"

#include <cstring>

#include "stm32f1xx_hal.h"

namespace Debug
{

namespace
{

constexpr uint32_t kLogRing         = 256U;  // power of two
constexpr uint32_t kLogEntryHeader  = 6U;    // len u8, level u8, tick u32
constexpr uint32_t kTxReserve       = 128U;  // left in the link TX ring for STATUS / INFO / ACK
constexpr uint16_t kDefaultPeriodMs = 100U;
constexpr uint16_t kMinPeriodMs     = 20U;
constexpr uint32_t kDescPerPump     = 4U;
constexpr uint32_t kLogsPerPump     = 4U;

// Watch table, appended under PRIMASK, read by the link task
const char *var_names[kMaxVars];
const volatile void *var_ptrs[kMaxVars];
uint8_t var_types[kMaxVars];
volatile uint32_t var_count = 0U;

uint16_t period_ms     = kDefaultPeriodMs;
uint32_t last_vars_ms  = 0U;
uint32_t desc_next     = kMaxVars;  // >= var_count: no description pending
uint32_t sig_count     = 0xFFFFFFFFU;
uint16_t sig_value     = 0U;

// Log ring: producers anywhere (PRIMASK), consumer the link task. Free running indices.
uint8_t log_ring[kLogRing];
volatile uint32_t log_head     = 0U;
volatile uint32_t log_tail     = 0U;
volatile uint32_t logs_dropped = 0U;
uint16_t log_seq               = 0U;

uint16_t Crc16(uint16_t crc, const uint8_t *data, uint32_t len)
{
    while (len-- != 0U)
    {
        crc = static_cast<uint16_t>(crc ^ (static_cast<uint16_t>(*data++) << 8));
        for (uint32_t i = 0U; i < 8U; i++)
            crc = static_cast<uint16_t>((crc & 0x8000U) != 0U ? ((crc << 1) ^ 0x1021U) : (crc << 1));
    }
    return crc;
}

uint32_t NameLength(const char *name)
{
    uint32_t n = 0U;
    while (n < PL_VAR_NAME_MAX && name[n] != '\0')
        n++;
    return n;
}

uint32_t ReadVar(uint32_t i)
{
    const volatile void *p = var_ptrs[i];
    switch (static_cast<VarType>(var_types[i]))
    {
        case VarType::U8:
            return *static_cast<const volatile uint8_t *>(p);
        case VarType::I8:
            return static_cast<uint32_t>(static_cast<int32_t>(*static_cast<const volatile int8_t *>(p)));
        case VarType::U16:
            return *static_cast<const volatile uint16_t *>(p);
        case VarType::I16:
            return static_cast<uint32_t>(static_cast<int32_t>(*static_cast<const volatile int16_t *>(p)));
        case VarType::U32:
        case VarType::I32:
            return *static_cast<const volatile uint32_t *>(p);
        case VarType::F32:
        {
            const float f = *static_cast<const volatile float *>(p);
            uint32_t bits;
            std::memcpy(&bits, &f, sizeof(bits));
            return bits;
        }
        case VarType::Bool:
            return *static_cast<const volatile bool *>(p) ? 1U : 0U;
    }
    return 0U;
}

/** Decimal, at most 11 chars + NUL */
void FormatInt(int32_t value, char *out)
{
    char tmp[12];
    uint32_t n   = 0U;
    uint32_t mag = (value < 0) ? (0U - static_cast<uint32_t>(value)) : static_cast<uint32_t>(value);
    do
    {
        tmp[n++] = static_cast<char>('0' + (mag % 10U));
        mag /= 10U;
    } while (mag != 0U);
    uint32_t k = 0U;
    if (value < 0)
        out[k++] = '-';
    while (n != 0U)
        out[k++] = tmp[--n];
    out[k] = '\0';
}

void Push(Level level, const char *text, const char *suffix)
{
    char line[PL_LOG_TEXT_MAX];
    uint32_t n = 0U;
    for (const char *s = text; s != nullptr && *s != '\0' && n < PL_LOG_TEXT_MAX; s++)
        line[n++] = *s;
    if (suffix != nullptr && n < PL_LOG_TEXT_MAX)
    {
        line[n++] = ' ';
        for (const char *s = suffix; *s != '\0' && n < PL_LOG_TEXT_MAX; s++)
            line[n++] = *s;
    }
    const uint32_t tick = HAL_GetTick();
    const uint32_t need = kLogEntryHeader + n;

    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t head = log_head;
    if (kLogRing - (head - log_tail) < need)
    {
        logs_dropped = logs_dropped + 1U;
        __set_PRIMASK(primask);
        return;
    }
    const uint8_t hdr[kLogEntryHeader] = {static_cast<uint8_t>(n),
                                          static_cast<uint8_t>(level),
                                          static_cast<uint8_t>(tick),
                                          static_cast<uint8_t>(tick >> 8),
                                          static_cast<uint8_t>(tick >> 16),
                                          static_cast<uint8_t>(tick >> 24)};
    for (uint32_t i = 0U; i < kLogEntryHeader; i++)
        log_ring[(head + i) & (kLogRing - 1U)] = hdr[i];
    for (uint32_t i = 0U; i < n; i++)
        log_ring[(head + kLogEntryHeader + i) & (kLogRing - 1U)] = static_cast<uint8_t>(line[i]);
    log_head = head + need;
    __set_PRIMASK(primask);
}

}  // namespace

bool WatchRaw(const char *name, const volatile void *ptr, VarType type)
{
    if (name == nullptr || ptr == nullptr)
        return false;
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t i = var_count;
    const bool ok    = i < kMaxVars;
    if (ok)
    {
        var_names[i] = name;
        var_ptrs[i]  = ptr;
        var_types[i] = static_cast<uint8_t>(type);
        var_count    = i + 1U;  // publish last
    }
    __set_PRIMASK(primask);
    return ok;
}

void Log(Level level, const char *text) { Push(level, text, nullptr); }

void Log(Level level, const char *text, int32_t value)
{
    char num[12];
    FormatInt(value, num);
    Push(level, text, num);
}

void Configure(const PlDebugConfig &cfg)
{
    const uint16_t p = cfg.period_ms;
    period_ms        = (p != 0U && p < kMinPeriodMs) ? kMinPeriodMs : p;
    if ((cfg.flags & PL_DEBUG_SEND_DESC) != 0U)
        desc_next = 0U;
}

uint32_t VarCount() { return var_count; }

uint16_t VarSignature()
{
    const uint32_t count = var_count;
    if (count != sig_count)
    {
        uint16_t crc = 0xFFFFU;
        for (uint32_t i = 0U; i < count; i++)
        {
            crc = Crc16(crc, &var_types[i], 1U);
            crc = Crc16(crc, reinterpret_cast<const uint8_t *>(var_names[i]), NameLength(var_names[i]));
        }
        sig_value = crc;
        sig_count = count;
    }
    return sig_value;
}

uint32_t LogsDropped() { return logs_dropped; }

void Pump(SendFn send, void *ctx, uint32_t now_ms, uint32_t tx_free)
{
    // ---- log lines (the consumer owns log_tail, producers only append) ----
    for (uint32_t k = 0U; k < kLogsPerPump && log_tail != log_head; k++)
    {
        const uint32_t tail = log_tail;
        uint8_t hdr[kLogEntryHeader];
        for (uint32_t i = 0U; i < kLogEntryHeader; i++)
            hdr[i] = log_ring[(tail + i) & (kLogRing - 1U)];
        const uint32_t len  = hdr[0];
        const uint32_t need = PL_MSG_OVERHEAD + sizeof(PlLogHeader) + len;
        if (tx_free < need + kTxReserve)
            break;

        uint8_t text[PL_LOG_TEXT_MAX];
        for (uint32_t i = 0U; i < len; i++)
            text[i] = log_ring[(tail + kLogEntryHeader + i) & (kLogRing - 1U)];
        PlLogHeader h{};
        h.level     = hdr[1];
        h.seq       = log_seq;
        h.uptime_ms = static_cast<uint32_t>(hdr[2]) | (static_cast<uint32_t>(hdr[3]) << 8) |
                      (static_cast<uint32_t>(hdr[4]) << 16) | (static_cast<uint32_t>(hdr[5]) << 24);
        if (!send(ctx, PL_MSG_LOG, &h, sizeof(h), text, static_cast<uint8_t>(len)))
            break;
        log_seq  = static_cast<uint16_t>(log_seq + 1U);
        log_tail = tail + kLogEntryHeader + len;
        tx_free -= need;
    }

    // ---- variable descriptions, a few at a time ----
    const uint32_t count = var_count;
    for (uint32_t k = 0U; k < kDescPerPump && desc_next < count; k++)
    {
        const uint32_t len  = NameLength(var_names[desc_next]);
        const uint32_t need = PL_MSG_OVERHEAD + sizeof(PlVarDesc) + len;
        if (tx_free < need + kTxReserve)
            break;
        PlVarDesc d{};
        d.index = static_cast<uint8_t>(desc_next);
        d.type  = var_types[desc_next];
        d.count = static_cast<uint8_t>(count);
        if (!send(ctx, PL_MSG_VAR_DESC, &d, sizeof(d), var_names[desc_next], static_cast<uint8_t>(len)))
            break;
        desc_next++;
        tx_free -= need;
    }

    // ---- values: all chunks of one sample or none ----
    if (period_ms == 0U || count == 0U || now_ms - last_vars_ms < period_ms)
        return;
    const uint32_t msgs = (count + PL_VARS_MAX - 1U) / PL_VARS_MAX;
    const uint32_t need = msgs * (PL_MSG_OVERHEAD + sizeof(PlVarsHeader)) + count * 4U;
    if (tx_free < need + kTxReserve)
        return;  // try again on the next pump
    last_vars_ms = now_ms;
    for (uint32_t first = 0U; first < count; first += PL_VARS_MAX)
    {
        const uint32_t n = (count - first < PL_VARS_MAX) ? (count - first) : PL_VARS_MAX;
        uint32_t values[PL_VARS_MAX];
        for (uint32_t i = 0U; i < n; i++)
            values[i] = ReadVar(first + i);
        PlVarsHeader h{};
        h.first     = static_cast<uint8_t>(first);
        h.count     = static_cast<uint8_t>(n);
        h.uptime_ms = now_ms;
        send(ctx, PL_MSG_VARS, &h, sizeof(h), values, static_cast<uint8_t>(n * 4U));
    }
}

}  // namespace Debug
