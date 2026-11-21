/*
 * Input voltage monitor: VIN -> 100k -> PA4 (ADC1_IN4) -> 10k -> GND, VIN = V(PA4) * 11.
 * Ported from led_test_er/Core/Src/power_monitor.c.
 *
 * One conversion per SysTick (1 ms): Tick() reads the result of the previous conversion and starts the
 * next one, so it never waits for the ADC. The divider source impedance (~9.1k) needs the long sampling
 * time (239.5 cycles, set in MX_ADC1_Init / the .ioc).
 *
 * Detection: a fast average (~4 ms) is compared with a slow average (~1 s). When the input falls faster
 * than the slow average can follow, the fast value drops kDropPct below it -> Fail. A slow drift (or a
 * slow supply ramp) is followed by the slow average and does not trigger. The detector only arms after
 * the input was above kArmMinMv for kSettleMs, so running on USB / SWD without the input supply never
 * triggers. After a Fail the input must come back to kRecoverPct of the pre-fail level for kRecoverMs.
 *
 * The monitor only reports. Motor current can sag the battery for a few ms, so do not reset or stop the
 * robot on Fail without testing that on the real machine.
 */

#pragma once

#include <cstdint>

#include "stm32f1xx_hal.h"

namespace Hardware
{

class PowerMonitor
{
   public:
    enum class State : uint8_t
    {
        Off,     // no input voltage (USB / SWD powered), or not initialized
        Arming,  // input present, waiting until it is stable
        Good,
        Fail,  // input dropped fast, running on the capacitors
    };

    /** Calibrate the ADC and start sampling (call after MX_ADC1_Init) */
    void Init(ADC_HandleTypeDef *hadc);
    /** Call every 1 ms (SysTick) */
    void Tick();

    State GetState() const { return state; }
    /** Filtered input voltage (~4 ms) */
    uint32_t InputMv() const { return fast_mv; }
    /** Times the input became Good (first arm + every recovery) */
    uint32_t GoodCount() const { return good_count; }

   private:
    void Sample(uint32_t mv);

    volatile State state         = State::Off;
    volatile uint32_t fast_mv    = 0U;
    volatile uint32_t good_count = 0U;
    bool running                 = false;
    bool first_sample            = true;
    uint32_t fast_acc            = 0U;  // mV << kFastShift
    uint32_t slow_acc            = 0U;  // mV << kSlowShift
    uint32_t counter             = 0U;  // settle / confirm / recover time in ms
    uint32_t lost_counter        = 0U;  // after a fail: time without input in ms
    uint32_t fail_ref_mv         = 0U;
};

/** The instance sampled by PowerMonitor_Tick() */
extern PowerMonitor power_monitor;

}  // namespace Hardware
