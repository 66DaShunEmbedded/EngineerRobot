# ws2812

WS2812 / WS2812B driver for STM32F103 (HAL), timer PWM + DMA.

| File | Content |
|---|---|
| `ws2812_strip.*`  | Layer 1: linear LED string (`Hardware::Ws2812Strip`) |
| `ws2812_matrix.*` | Layer 2: matrix of tiles (serpentine or progressive) mapped onto a string (`Hardware::Ws2812Matrix`) |
| `ws2812_color.hpp`| `Rgb`, `Hsv()` |
| `ws2812_irq.h`    | C entry `Ws2812_DmaIrqHandler()` for manual IRQ routing |

## Hardware

| Pin | Timer | DMA |
|---|---|---|
| PA0 | TIM2_CH1 | DMA1_Channel5 |
| PA1 | TIM2_CH2 | DMA1_Channel7 |

- CubeMX: TIM2 CH1/CH2 as *PWM Generation*, PSC = 0. ARR is overwritten by `Init()` (800 kHz).
- DMA does **not** need to be set up in CubeMX; the driver programs the channel registers.
- `DMA1_Channel5_IRQHandler` / `DMA1_Channel7_IRQHandler` are defined by the library.
  If CubeMX later generates them, define `WS2812_OWN_DMA1_CH5_IRQ=0` (and/or `_CH7_`)
  and call `Ws2812_DmaIrqHandler(5)` / `(7)` from the generated handler.
- DMA paced by the timer's update event instead (`Config::request = DmaRequest::Update`):
  TIM1_UP → Channel5, TIM2_UP → Channel2, TIM3_UP → Channel3, TIM4_UP → Channel7, one string per timer.
  This robot: the matrix on PA1 uses TIM2_UP / DMA1_Channel2, because Channel7 is USART2_TX (Pi link).
  The handler of a channel CubeMX does not generate is defined in `stm32f1xx_it.c` (USER CODE 1).
- `ShowSolid(color)` sends one color to all LEDs without a pixel buffer (blanking a `ShowRaw()`-only matrix).
- `Start()` / `Stop()` update the shared `TIMx->DIER` with interrupts masked, so strings on one timer can be
  started from different contexts (task and IRQ).
- WS2812 needs ~0.7 x VDD for a logic high; at 5 V supply a 3.3 V signal is marginal.
  Use a level shifter (e.g. 74AHCT125) or power the first LED slightly lower if it flickers.

RAM: 192 bytes DMA buffer per string + 3 bytes per LED (user array). The buffer holds
2 x `WS2812_DMA_LEDS_PER_HALF` (default 4) LEDs and is refilled one half at a time in the DMA
half/full interrupt. Each refill must finish within `WS2812_DMA_LEDS_PER_HALF` x 30 us, shared by
all strings on the same timer (their IRQs fire together). The refill code is always compiled
with `-O2` (also in Debug). `UnderrunCount()` counts refills that came too late; if it grows,
raise `WS2812_DMA_LEDS_PER_HALF` or shorten ISRs that can preempt the DMA IRQ.

## Usage

```cpp
#include "ws2812_matrix.hpp"

extern TIM_HandleTypeDef htim2;

namespace
{
Hardware::Rgb string_pixels[30];
Hardware::Rgb matrix_pixels[2 * 8 * 8];

Hardware::Ws2812Strip led_string({
    .tim     = &htim2,
    .channel = TIM_CHANNEL_1,  // PA0
    .pixels  = string_pixels,
    .count   = 30,
});

Hardware::Ws2812Strip matrix_string({
    .tim        = &htim2,
    .channel    = TIM_CHANNEL_2,  // PA1
    .pixels     = matrix_pixels,
    .count      = 2 * 8 * 8,
    .brightness = 40,
});

// Two 8x8 tiles side by side, S-wired (default), data in at the upper-left.
// For progressive tiles add: .lines = Hardware::Ws2812Matrix::LineOrder::Progressive
Hardware::Ws2812Matrix matrix({
    .strip   = &matrix_string,
    .tiles_x = 2,
    .tiles_y = 1,
});
}  // namespace

extern "C" void LedDemo()
{
    led_string.Init();
    matrix_string.Init();
    matrix.Init();

    for (uint16_t hue = 0;; hue += 3)
    {
        for (uint16_t i = 0; i < led_string.Count(); i++)
            led_string.SetPixel(i, Hardware::Hsv(hue + i * 12, 255, 64));

        matrix.Clear();
        for (uint16_t x = 0; x < matrix.Width(); x++)
            matrix.SetPixel(x, (x + hue / 10) % matrix.Height(), Hardware::Hsv(hue + x * 20, 255, 255));

        led_string.Show();          // non-blocking, both strings transmit in parallel
        matrix.ShowBlocking();
        while (led_string.IsBusy())
        {
        }
        HAL_Delay(20);
    }
}
```

Call `LedDemo()` from `main.c` (`USER CODE BEGIN 2`) after `MX_TIM2_Init()`.

## Matrix layout options

`(0, 0)` is the upper-left pixel, x right, y down.

| Field | Meaning |
|---|---|
| `tile_width`, `tile_height` | pixels per tile (default 8 x 8) |
| `tiles_x`, `tiles_y` | tile grid |
| `wiring` | `Rows`: LED lines run horizontally; `Columns`: vertically |
| `lines` | `LineOrder::Serpentine` (S shape, default) / `LineOrder::Progressive` (every line starts at the same side) |
| `order` | tile chain order: `RowMajor` (left->right, then down) / `ColumnMajor` |
| `chain` | tile rows/columns: `Progressive` (default) / `Serpentine` (every other one chained backwards) |
| `start_index` | matrix starts at this LED on the string (string + matrix on one pin) |

`SetFrame(const Rgb *frame)` copies a row-major `Width() * Height()` image into the string.
Pixels written while a frame is being sent may show up in that frame (no tearing protection);
wait for `!IsBusy()` first if that matters.
