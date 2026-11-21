/*
 * WS2812 / WS2812B driver, layer 1: a linear LED string.
 *
 * Hardware: one timer PWM channel + the DMA1 channel wired to that CC request (default), e.g.
 *   PA0 -> TIM2_CH1 -> DMA1_Channel5
 *   PA1 -> TIM2_CH2 -> DMA1_Channel7 (this robot: PA1 uses TIM2_UP -> DMA1_Channel2, see below)
 * Other supported pairs (STM32F103): TIM1_CH1..4, TIM2_CH1..4, TIM3_CH1/3/4, TIM4_CH1..3.
 *
 * Alternatively the DMA can be paced by the timer's update event (Config::request = Update):
 *   TIM1_UP -> DMA1_Channel5, TIM2_UP -> DMA1_Channel2, TIM3_UP -> DMA1_Channel3, TIM4_UP -> DMA1_Channel7
 * Only one string per timer can use it. It frees the CC channel's DMA for something else, e.g. PA0
 * (TIM2_CH1) via TIM2_UP on DMA1_Channel2, so DMA1_Channel5 is left for TIM4_CH3 (PWM audio).
 *
 * The timer must be configured by CubeMX as "PWM Generation" on the channel (PSC = 0,
 * any ARR). Init() overwrites ARR to get 800 kHz, so every channel on the same timer
 * runs at the WS2812 bit rate. DMA does NOT need to be configured in CubeMX: the driver
 * programs the DMA channel registers itself.
 *
 * Transfer: circular DMA (byte -> CCRx) over a double buffer of 2 x WS2812_DMA_LEDS_PER_HALF
 * LEDs (192 bytes per string by default). The half / full transfer interrupt encodes the
 * next LEDs into the half that was just read, so RAM does not grow with LED count.
 * The refill must finish before DMA wraps around to that half, i.e. within
 * WS2812_DMA_LEDS_PER_HALF * 30 us, shared by all strings whose IRQs fire together
 * (strings on the same timer do). The hot path is always built with -O2, also in Debug.
 * A late refill is counted in UnderrunCount().
 *
 * IRQ routing: by default this library defines DMA1_Channel5_IRQHandler and
 * DMA1_Channel7_IRQHandler (PA0 / PA1). If CubeMX generates those handlers later,
 * set WS2812_OWN_DMA1_CHx_IRQ to 0 and call Ws2812_DmaIrqHandler(x) from them instead.
 */

#pragma once

#include "stm32f1xx_hal.h"
#include "ws2812_color.hpp"
#include "ws2812_irq.h"

#ifndef WS2812_OWN_DMA1_CH5_IRQ
#define WS2812_OWN_DMA1_CH5_IRQ 1  // PA0, TIM2_CH1
#endif
#ifndef WS2812_OWN_DMA1_CH7_IRQ
#define WS2812_OWN_DMA1_CH7_IRQ 1  // PA1, TIM2_CH2
#endif
#ifndef WS2812_DMA_IRQ_PRIORITY
#define WS2812_DMA_IRQ_PRIORITY 0U
#endif
#ifndef WS2812_DMA_LEDS_PER_HALF
#define WS2812_DMA_LEDS_PER_HALF 4U  // more = more IRQ latency tolerance, 48 bytes RAM per LED
#endif

namespace Hardware
{

class Ws2812Strip
{
   public:
    enum class ColorOrder : uint8_t
    {
        GRB,  // WS2812 / WS2812B
        RGB,
    };

    // Timer event that paces the DMA (one transfer per bit)
    enum class DmaRequest : uint8_t
    {
        CaptureCompare,  // TIMx_CHy request of the output channel (default)
        Update,          // TIMx_UP request, see the table above
    };

    struct Config
    {
        TIM_HandleTypeDef *tim = nullptr;  // timer handle, e.g. &htim2
        uint32_t channel       = 0U;       // TIM_CHANNEL_1 (PA0) / TIM_CHANNEL_2 (PA1)
        Rgb *pixels            = nullptr;  // user owned static array, `count` elements (nullptr: ShowRaw() only)
        uint16_t count         = 0U;       // number of LEDs on the string

        ColorOrder order   = ColorOrder::GRB;
        uint8_t brightness = 255U;  // global scale, 255 = full

        // Default WS2812B timing, may be omitted
        uint16_t bit_ns   = 1250U;  // 800 kHz
        uint16_t t0h_ns   = 400U;
        uint16_t t1h_ns   = 800U;
        uint16_t reset_us = 300U;  // newer WS2812B need > 280 us

        DmaRequest request = DmaRequest::CaptureCompare;
    };

    explicit Ws2812Strip(const Config &init_config);

    /** Configure timer period + DMA and start PWM with a low output. @return false on bad config */
    bool Init();

    void SetPixel(uint16_t index, Rgb color);
    void SetPixel(uint16_t index, uint8_t r, uint8_t g, uint8_t b) { SetPixel(index, Rgb{r, g, b}); }
    Rgb GetPixel(uint16_t index) const;
    void Fill(Rgb color);
    void Clear() { Fill(Rgb{}); }
    void SetBrightness(uint8_t brightness) { config.brightness = brightness; }

    /** Start sending the pixel buffer (non-blocking). @return false if still busy / not initialized */
    bool Show();
    /** True while a frame (including the reset gap) is on the wire */
    bool IsBusy() const { return busy; }
    /** Show() and wait until the frame is out */
    void ShowBlocking();
    /**
     * Send pre-encoded data (non-blocking): 3 bytes per LED, already in wire order (e.g. G, R, B)
     * and brightness applied. `wire` is read by the DMA IRQ until IsBusy() is false.
     * @return false if still busy / not initialized
     */
    bool ShowRaw(const uint8_t *wire);
    /**
     * Send one color to every LED (non-blocking), brightness and color order applied.
     * Needs neither the pixel buffer nor a raw frame (e.g. to blank a ShowRaw()-only matrix).
     * @return false if still busy / not initialized
     */
    bool ShowSolid(Rgb color);

    uint16_t Count() const { return config.count; }
    /** Number of DMA refills that came too late (frame corrupted). Should stay 0. */
    uint32_t UnderrunCount() const { return underruns; }
    const Config &GetConfig() const { return config; }

    /** Called from the DMA channel IRQ */
    void DmaIrqHandler();
    /** Dispatch to the strip registered on DMA1 channel `dma_channel` (1..7) */
    static void DispatchIrq(uint8_t dma_channel);

   private:
    static constexpr uint16_t kBitsPerLed  = 24U;
    static constexpr uint16_t kLedsPerHalf = WS2812_DMA_LEDS_PER_HALF;
    static constexpr uint16_t kHalfLen     = kLedsPerHalf * kBitsPerLed;
    static constexpr uint16_t kBufLen      = 2U * kHalfLen;

    void EncodeHalf(uint8_t *dst, uint32_t first_led);
    bool Start(const uint8_t *wire, uint8_t step);
    void Stop();
    void SetDmaRequest(bool enable);

    Config config;

    DMA_Channel_TypeDef *dma = nullptr;
    IRQn_Type dma_irq        = NonMaskableInt_IRQn;
    uint8_t dma_index        = 0U;  // 0..6 = DMA1 channel 1..7
    uint32_t cc_dma_bit      = 0U;  // TIM_DIER_CCxDE / TIM_DIER_UDE

    uint8_t duty[2]     = {};  // CCR value for a 0 / 1 bit
    uint16_t reset_leds = 0U;  // LED-sized slots of low level after the data

    uint8_t buffer[kBufLen]     = {};
    const uint8_t *raw          = nullptr;  // ShowRaw() / ShowSolid() source, nullptr: encode from pixels
    uint8_t raw_step            = 3U;       // bytes per LED in `raw`: 3, or 0 for ShowSolid()
    uint8_t solid[3]            = {};       // ShowSolid() color in wire order
    volatile uint32_t sent_leds = 0U;  // LED slots already read by DMA
    volatile uint32_t underruns = 0U;
    volatile bool busy          = false;
    bool ready                  = false;

    static Ws2812Strip *instances[7];
};

}  // namespace Hardware
