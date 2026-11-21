/**
 * @file pi_task.cpp
 * @brief Raspberry Pi link task, see pi_task.hpp
 */

#include "pi_task.hpp"

#include <cstring>

#include "FreeRTOS.h"
#include "adc.h"
#include "app_tasks.hpp"
#include "debug/debug.hpp"
#include "pi_link/pi_link.hpp"
#include "power_monitor/power_monitor.hpp"
#include "strip_effects.hpp"
#include "task.h"
#include "tim.h"
#include "timers.h"

namespace MainTask
{

namespace
{

constexpr uint32_t kLoopMs         = 5U;     // link poll period (the data path itself is DMA + IRQ)
constexpr uint32_t kStripFrameMs   = 25U;    // strip animation: 40 fps
constexpr uint32_t kStripRefreshMs = 1000U;  // static strip: re-sent this often anyway (glitch recovery)
constexpr uint32_t kTasksMs        = 2000U;  // TASKS telemetry period

Hardware::Rgb strip_pixels[STRIP_LEDS];

Hardware::Ws2812Strip::Config StripConfig()
{
    Hardware::Ws2812Strip::Config c;
    c.tim     = &htim2;
    c.channel = TIM_CHANNEL_1;  // PA0, DMA1_Channel5
    c.pixels  = strip_pixels;
    c.count   = STRIP_LEDS;
    return c;
}

Hardware::Ws2812Strip::Config MatrixConfig()
{
    Hardware::Ws2812Strip::Config c;
    c.tim     = &htim2;
    c.channel = TIM_CHANNEL_2;  // PA1
    c.pixels  = nullptr;        // ShowRaw() / ShowSolid() only: frames come from the Pi
    c.count   = MATRIX_LEDS;
    c.request = Hardware::Ws2812Strip::DmaRequest::Update;  // DMA1_Channel2, Channel7 is USART2_TX
    return c;
}

Hardware::Ws2812Strip strip{StripConfig()};
Hardware::Ws2812Strip matrix{MatrixConfig()};
Hardware::PiLink link{matrix};
StripEffects effects{STRIP_LEDS};

/* ---- commands from the Pi ---- */

void OnCommand(void *ctx, uint8_t type, const uint8_t *payload, uint8_t len)
{
    (void)ctx;
    switch (type)
    {
        case PL_CMD_STRIP_GLOBAL:
        {
            PlStripGlobal cfg;
            if (len != sizeof(cfg))
                break;
            std::memcpy(&cfg, payload, sizeof(cfg));
            if (!effects.SetGlobal(cfg))
                Debug::Log(Debug::Level::Warn, "strip: bad global config");
            return;
        }
        case PL_CMD_STRIP_SEGMENT:
        {
            PlStripSegment cfg;
            if (len != sizeof(cfg))
                break;
            std::memcpy(&cfg, payload, sizeof(cfg));
            if (!effects.SetSegment(cfg))
                Debug::Log(Debug::Level::Warn, "strip: bad segment", cfg.index);
            return;
        }
        case PL_CMD_DEBUG:
        {
            PlDebugConfig cfg;
            if (len != sizeof(cfg))
                break;
            std::memcpy(&cfg, payload, sizeof(cfg));
            Debug::Configure(cfg);
            return;
        }
        default:
            break;
    }
    Debug::Log(Debug::Level::Warn, "pilink: unknown command", type);
}

bool SendToPi(void *ctx, uint8_t type, const void *head, uint8_t head_len, const void *data, uint8_t data_len)
{
    return static_cast<Hardware::PiLink *>(ctx)->Send(type, head, head_len, data, data_len);
}

/* ---- input power ---- */

uint8_t last_power_state = 0xFFU;

uint8_t PowerState()
{
    switch (Hardware::power_monitor.GetState())
    {
        case Hardware::PowerMonitor::State::Arming:
            return PL_POWER_ARMING;
        case Hardware::PowerMonitor::State::Good:
            return PL_POWER_GOOD;
        case Hardware::PowerMonitor::State::Fail:
            return PL_POWER_FAIL;
        default:
            return PL_POWER_OFF;
    }
}

void UpdatePower()
{
    const uint8_t state = PowerState();
    const uint32_t mv   = Hardware::power_monitor.InputMv();

    Hardware::PiLink::Telemetry &t = link.Telem();
    t.power_state                  = state;
    t.vin_mv                       = static_cast<uint16_t>(mv > 0xFFFFU ? 0xFFFFU : mv);
    t.power_events                 = static_cast<uint8_t>(Hardware::power_monitor.GoodCount());

    if (state == last_power_state)
        return;
    if (last_power_state != 0xFFU)
    {
        // Only reported: motor current can sag the battery, the Pi / the web page decide what it means
        PlEvent ev{};
        ev.kind      = PL_EVENT_POWER;
        ev.value     = state;
        ev.vin_mv    = t.vin_mv;
        ev.uptime_ms = HAL_GetTick();
        link.Send(PL_MSG_EVENT, &ev, sizeof(ev));
    }
    last_power_state = state;
}

/* ---- LED strip ---- */

uint32_t last_strip_ms   = 0U;
uint32_t last_strip_sent = 0U;

void UpdateStrip(uint32_t now)
{
    const uint32_t dt = now - last_strip_ms;
    if (dt < kStripFrameMs || strip.IsBusy())
        return;
    last_strip_ms = now;
    if (!effects.Animated() && !effects.Dirty() && now - last_strip_sent < kStripRefreshMs)
        return;
    effects.Render(strip_pixels, dt);
    strip.SetBrightness(effects.Brightness());
    if (strip.Show())
    {
        last_strip_sent = now;
        effects.ClearDirty();
    }
}

/* ---- task stacks + CPU (run time stats on the DWT cycle counter) ---- */

struct TaskStat
{
    TaskHandle_t handle;
    uint32_t last;  // run time counter at the start of the window
};

TaskStat task_stats[PL_TASKS_MAX];
uint32_t task_stat_count  = 0U;
uint32_t last_total       = 0U;
uint32_t last_tasks_ms    = 0U;
TaskHandle_t idle_handle  = nullptr;

void AddTask(TaskHandle_t handle)
{
    if (handle == nullptr || task_stat_count >= PL_TASKS_MAX)
        return;
    task_stats[task_stat_count].handle = handle;
    task_stats[task_stat_count].last   = ulTaskGetRunTimeCounter(handle);
    task_stat_count++;
}

void InitTaskStats(uint32_t now)
{
    TaskHandle_t const *app = nullptr;
    const uint32_t n        = appTasks(&app);
    for (uint32_t i = 0U; i < n; i++)
        AddTask(app[i]);
    idle_handle = xTaskGetIdleTaskHandle();
    AddTask(idle_handle);
#if (configUSE_TIMERS == 1)
    AddTask(xTimerGetTimerDaemonTaskHandle());
#endif
    last_total    = portGET_RUN_TIME_COUNTER_VALUE();
    last_tasks_ms = now;
}

void SendTasks(uint32_t now)
{
    const uint32_t total_now = portGET_RUN_TIME_COUNTER_VALUE();
    const uint32_t per_mille = (total_now - last_total) / 1000U;
    last_total               = total_now;
    if (per_mille == 0U)
        return;

    PlTaskEntry entries[PL_TASKS_MAX];
    uint32_t idle_pm = 0U;
    for (uint32_t i = 0U; i < task_stat_count; i++)
    {
        TaskStat &s      = task_stats[i];
        const uint32_t c = ulTaskGetRunTimeCounter(s.handle);
        uint32_t pm      = (c - s.last) / per_mille;
        s.last           = c;
        if (pm > 1000U)
            pm = 1000U;
        if (s.handle == idle_handle)
            idle_pm = pm;

        PlTaskEntry &e = entries[i];
        std::memset(e.name, 0, sizeof(e.name));
        std::strncpy(e.name, pcTaskGetName(s.handle), sizeof(e.name));
        e.stack_free_words = static_cast<uint16_t>(uxTaskGetStackHighWaterMark(s.handle));
        e.cpu_permille     = static_cast<uint16_t>(pm);
    }

    const uint16_t cpu          = static_cast<uint16_t>(1000U - idle_pm);
    link.Telem().cpu_permille   = cpu;
    PlTasksHeader hdr{};
    hdr.count        = static_cast<uint8_t>(task_stat_count);
    hdr.cpu_permille = cpu;
    hdr.window_ms    = now - last_tasks_ms;
    last_tasks_ms    = now;
    link.Send(PL_MSG_TASKS, &hdr, sizeof(hdr), entries, static_cast<uint8_t>(task_stat_count * sizeof(PlTaskEntry)));
}

}  // namespace

void piLinkTask(void *parameter)
{
    (void)parameter;

    Hardware::power_monitor.Init(&hadc1);
    const bool strip_ok  = strip.Init();
    const bool matrix_ok = matrix.Init();
    const bool link_ok   = matrix_ok && link.Init(&OnCommand, nullptr);
    if (strip_ok)
    {
        strip.Clear();
        strip.Show();
    }

    registerRobotDebug();
    Debug::Watch("sys.vin_mv", &link.Telem().vin_mv);
    Debug::Watch("sys.cpu_pm", &link.Telem().cpu_permille);
    Debug::Watch("pilink.state", link.StateVar());
    if (!strip_ok)
        Debug::Log(Debug::Level::Error, "strip init failed");
    if (!link_ok)
        Debug::Log(Debug::Level::Error, "pi link init failed");
    Debug::Log(Debug::Level::Info, "pilink: boot, reset flags", link.ResetFlags());

    link.Telem().strip_leds = STRIP_LEDS;
    InitTaskStats(HAL_GetTick());

    TickType_t wake = xTaskGetTickCount();
    while (true)
    {
        vTaskDelayUntil(&wake, pdMS_TO_TICKS(kLoopMs));
        const uint32_t now = HAL_GetTick();

        UpdatePower();
        Hardware::PiLink::Telemetry &t = link.Telem();
        t.strip_crc                    = effects.Crc();
        t.led_underruns                = static_cast<uint16_t>(strip.UnderrunCount());
        t.vars_count                   = static_cast<uint8_t>(Debug::VarCount());
        t.vars_sig                     = Debug::VarSignature();
        t.logs_dropped                 = static_cast<uint16_t>(Debug::LogsDropped());

        if (link_ok)
        {
            link.Poll();
            Debug::Pump(&SendToPi, &link, now, link.TxFree());
            if (now - last_tasks_ms >= kTasksMs)
                SendTasks(now);
        }
        if (strip_ok)
            UpdateStrip(now);
    }
}

}  // namespace MainTask
