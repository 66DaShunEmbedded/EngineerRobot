#include "power_monitor/power_monitor.hpp"

#include "power_monitor/power_monitor_irq.h"

namespace Hardware
{

namespace
{

/* ---- adjust to the hardware ---- */
constexpr uint32_t kVddaMv         = 3300U;
constexpr uint32_t kDividerRatio   = 11U;     // (100k + 10k) / 10k
constexpr uint32_t kArmMinMv       = 4000U;   // input below this = not connected
constexpr uint32_t kSettleMs       = 500U;    // input valid this long before arming
constexpr uint32_t kDropPct        = 10U;     // fast average this far below the slow average = fail
constexpr uint32_t kDropConfirmMs  = 3U;      // ... for this many consecutive samples (noise / spikes)
constexpr uint32_t kRecoverPct     = 95U;     // after a fail: back above this % of the pre-fail level ...
constexpr uint32_t kRecoverMs      = 500U;    // ... for this long = good again
constexpr uint32_t kLostMs         = 50U;     // after a fail: input below kArmMinMv this long = gone

constexpr uint32_t kFastShift = 2U;   // tau = 4 ms
constexpr uint32_t kSlowShift = 10U;  // tau = 1024 ms

}  // namespace

PowerMonitor power_monitor;

void PowerMonitor::Init(ADC_HandleTypeDef *hadc)
{
    HAL_ADCEx_Calibration_Start(hadc);
    HAL_ADC_Start(hadc);  // first conversion, ADON + software trigger (EXTTRIG = SWSTART)
    state   = State::Arming;
    counter = 0U;
    running = true;
}

void PowerMonitor::Tick()
{
    if (!running)
        return;
    if (ADC1->SR & ADC_SR_EOC)
    {
        const uint32_t raw = ADC1->DR & 0xFFFU;  // reading DR clears EOC
        Sample(raw * kVddaMv * kDividerRatio / 4095U);
    }
    ADC1->CR2 |= ADC_CR2_SWSTART;  // ~21 us at 12 MHz ADC clock, done long before the next tick
}

void PowerMonitor::Sample(uint32_t mv)
{
    if (first_sample)
    {
        first_sample = false;
        fast_acc     = mv << kFastShift;
        slow_acc     = mv << kSlowShift;
    }
    fast_acc            = fast_acc - (fast_acc >> kFastShift) + mv;
    const uint32_t fast = fast_acc >> kFastShift;
    fast_mv             = fast;

    switch (state)
    {
        case State::Off:
        case State::Arming:
            slow_acc = slow_acc - (slow_acc >> kSlowShift) + mv;
            counter  = (fast >= kArmMinMv) ? counter + 1U : 0U;
            state    = (fast >= kArmMinMv) ? State::Arming : State::Off;
            if (counter >= kSettleMs)
            {
                counter    = 0U;
                state      = State::Good;
                good_count = good_count + 1U;
            }
            break;

        case State::Good:
        {
            const uint32_t slow = slow_acc >> kSlowShift;
            if (fast < slow * (100U - kDropPct) / 100U)
            {
                if (++counter >= kDropConfirmMs)
                {
                    counter     = 0U;
                    fail_ref_mv = slow;
                    state       = State::Fail;
                }
                break;  // the slow average holds the pre-drop level while confirming
            }
            counter  = 0U;
            slow_acc = slow_acc - (slow_acc >> kSlowShift) + mv;
            if (fast < kArmMinMv)
                state = State::Off;  // input drifted away slowly
            break;
        }

        case State::Fail:
            counter      = (fast >= fail_ref_mv * kRecoverPct / 100U) ? counter + 1U : 0U;
            lost_counter = (fast < kArmMinMv) ? lost_counter + 1U : 0U;
            if (counter >= kRecoverMs)
            {
                counter    = 0U;
                slow_acc   = fast << kSlowShift;
                state      = State::Good;
                good_count = good_count + 1U;
            }
            else if (lost_counter >= kLostMs)
            {
                // Still alive without input: the MCU is powered from elsewhere (USB / SWD)
                lost_counter = 0U;
                counter      = 0U;
                slow_acc     = fast << kSlowShift;
                state        = State::Off;
            }
            break;
    }
}

}  // namespace Hardware

extern "C" void PowerMonitor_Tick(void) { Hardware::power_monitor.Tick(); }
