# ws2812

WS2812 / WS2812B driver for STM32F103 (HAL), timer PWM + DMA: a linear LED string.

| File | Content |
|---|---|
| `ws2812_strip.*`  | LED string (`Hardware::Ws2812Strip`): pixel buffer, raw frames, solid color |
| `ws2812_color.hpp`| `Rgb`, `Hsv()` |
| `ws2812_irq.h`    | C entry `Ws2812_DmaIrqHandler()` for manual IRQ routing |

The 32×16 display is driven as a plain string too: everything matrix related (wiring order, rotation,
gamma, brightness, text, images, video) is rendered on the Raspberry Pi (`pi/erlink`), and the MCU sends
the finished wire bytes with `ShowRaw()` (see `Modules/pi_link`).

## Hardware

| Pin | Timer | DMA (this robot) |
|---|---|---|
| PA0 | TIM2_CH1 | DMA1_Channel5 (TIM2_CH1 request) — LED strip |
| PA1 | TIM2_CH2 | DMA1_Channel2 (TIM2_UP request) — display |

- CubeMX: TIM2 CH1/CH2 as *PWM Generation*, PSC = 0. ARR is overwritten by `Init()` (800 kHz).
- DMA does **not** need to be set up in CubeMX; the driver programs the channel registers.
- By default the DMA is paced by the channel's CC request (PA0 → DMA1_Channel5, PA1 → DMA1_Channel7).
  `DMA1_Channel5_IRQHandler` / `DMA1_Channel7_IRQHandler` are defined by the library; if CubeMX generates
  them, define `WS2812_OWN_DMA1_CH5_IRQ=0` (and/or `_CH7_`) and call `Ws2812_DmaIrqHandler(5)` / `(7)`.
- DMA paced by the timer's update event instead (`Config::request = DmaRequest::Update`):
  TIM1_UP → Channel5, TIM2_UP → Channel2, TIM3_UP → Channel3, TIM4_UP → Channel7, one string per timer.
  This robot: the display on PA1 uses TIM2_UP / DMA1_Channel2, because Channel7 is USART2_TX (Pi link).
  The handler of a channel CubeMX does not generate is defined in `stm32f1xx_it.c` (USER CODE 1).
- `Start()` / `Stop()` update the shared `TIMx->DIER` with interrupts masked, so strings on one timer can be
  started from different contexts (task and IRQ).
- WS2812 needs ~0.7 x VDD for a logic high; at 5 V supply a 3.3 V signal is marginal.
  Use a level shifter (e.g. 74AHCT125) or power the first LED slightly lower if it flickers.

RAM: 192 bytes DMA buffer per string + 3 bytes per LED (user array, not needed for `ShowRaw()` /
`ShowSolid()`). The buffer holds 2 x `WS2812_DMA_LEDS_PER_HALF` (default 4) LEDs and is refilled one half
at a time in the DMA half/full interrupt. Each refill must finish within `WS2812_DMA_LEDS_PER_HALF` x 30 us,
shared by all strings on the same timer (their IRQs fire together). The refill code is always compiled
with `-O2` (also in Debug). `UnderrunCount()` counts refills that came too late; if it grows,
raise `WS2812_DMA_LEDS_PER_HALF` or shorten ISRs that can preempt the DMA IRQ.

## Usage

```cpp
#include "ws2812/ws2812_strip.hpp"

extern TIM_HandleTypeDef htim2;

namespace
{
Hardware::Rgb pixels[100];

Hardware::Ws2812Strip::Config StripConfig()
{
    Hardware::Ws2812Strip::Config c;
    c.tim        = &htim2;
    c.channel    = TIM_CHANNEL_1;  // PA0
    c.pixels     = pixels;
    c.count      = 100;
    c.brightness = 48;
    return c;
}

Hardware::Ws2812Strip strip{StripConfig()};
}  // namespace

void Demo()
{
    strip.Init();
    for (uint16_t hue = 0;; hue += 3)
    {
        if (!strip.IsBusy())
        {
            for (uint16_t i = 0; i < strip.Count(); i++)
                strip.SetPixel(i, Hardware::Hsv(hue + i * 12, 255, 255));
            strip.Show();  // non-blocking
        }
        vTaskDelay(pdMS_TO_TICKS(20));
    }
}
```

| Call | |
|---|---|
| `Show()` | send the pixel buffer (brightness + color order applied while encoding) |
| `ShowRaw(wire)` | send 3 bytes per LED that are already in wire order (e.g. a frame from the Pi) |
| `ShowSolid(color)` | one color on every LED, no buffer needed (blanking) |
| `IsBusy()` | a frame (incl. the reset gap) is on the wire; buffers must not change before it is false |
