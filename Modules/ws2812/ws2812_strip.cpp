#include "ws2812_strip.hpp"

// The DMA refill runs under a hard deadline; keep it fast even in -O0 Debug builds
#define WS2812_HOT __attribute__((optimize("O2")))

namespace Hardware
{

Ws2812Strip *Ws2812Strip::instances[7] = {};

namespace
{

DMA_Channel_TypeDef *const kDmaChannels[7] = {
    DMA1_Channel1,
    DMA1_Channel2,
    DMA1_Channel3,
    DMA1_Channel4,
    DMA1_Channel5,
    DMA1_Channel6,
    DMA1_Channel7,
};

/** DMA1 channel (1..7) serving TIMx_CHy capture/compare request, 0 if none (RM0008 table 78) */
uint8_t LookupDmaChannel(const TIM_TypeDef *tim, uint32_t channel)
{
    const uint32_t ch = channel / 4U;  // TIM_CHANNEL_1..4 -> 0..3
    if (ch > 3U)
        return 0U;

    static const uint8_t tim1[4] = {2U, 3U, 6U, 4U};
    static const uint8_t tim2[4] = {5U, 7U, 1U, 7U};
    static const uint8_t tim3[4] = {6U, 0U, 2U, 3U};
    static const uint8_t tim4[4] = {1U, 4U, 5U, 0U};

    if (tim == TIM1)
        return tim1[ch];
    if (tim == TIM2)
        return tim2[ch];
    if (tim == TIM3)
        return tim3[ch];
    if (tim == TIM4)
        return tim4[ch];
    return 0U;
}

/** DMA1 channel (1..7) serving the TIMx_UP request, 0 if none (RM0008 table 78) */
uint8_t LookupUpdateDmaChannel(const TIM_TypeDef *tim)
{
    if (tim == TIM1)
        return 5U;
    if (tim == TIM2)
        return 2U;
    if (tim == TIM3)
        return 3U;
    if (tim == TIM4)
        return 7U;
    return 0U;
}

/** Counter clock of the timer after its prescaler */
uint32_t TimerCounterClock(const TIM_TypeDef *tim)
{
    uint32_t clk = 0U;
    if (tim == TIM1)
    {
        clk = HAL_RCC_GetPCLK2Freq();
        if ((RCC->CFGR & RCC_CFGR_PPRE2) != RCC_CFGR_PPRE2_DIV1)
            clk *= 2U;
    }
    else
    {
        clk = HAL_RCC_GetPCLK1Freq();
        if ((RCC->CFGR & RCC_CFGR_PPRE1) != RCC_CFGR_PPRE1_DIV1)
            clk *= 2U;
    }
    return clk / (tim->PSC + 1U);
}

uint32_t NsToTicks(uint32_t clk_hz, uint32_t ns) { return ((clk_hz / 1000U) * ns + 500000U) / 1000000U; }

}  // namespace

Ws2812Strip::Ws2812Strip(const Config &init_config) { config = init_config; }

bool Ws2812Strip::Init()
{
    ready = false;
    if (config.tim == nullptr || config.count == 0U)
        return false;

    TIM_TypeDef *tim  = config.tim->Instance;
    const bool update = (config.request == DmaRequest::Update);

    const uint8_t dma_ch = update ? LookupUpdateDmaChannel(tim) : LookupDmaChannel(tim, config.channel);
    if (dma_ch == 0U)
        return false;
    dma_index = static_cast<uint8_t>(dma_ch - 1U);
    if (instances[dma_index] != nullptr && instances[dma_index] != this)
        return false;  // e.g. TIM2_CH2 and TIM2_CH4 share DMA1_Channel7
    dma     = kDmaChannels[dma_index];
    dma_irq = static_cast<IRQn_Type>(DMA1_Channel1_IRQn + dma_index);

    // Bit timing
    const uint32_t clk    = TimerCounterClock(tim);
    const uint32_t period = NsToTicks(clk, config.bit_ns);
    const uint32_t t0h    = NsToTicks(clk, config.t0h_ns);
    const uint32_t t1h    = NsToTicks(clk, config.t1h_ns);
    if (period < 2U || period > 256U || t0h == 0U || t1h >= period)
        return false;  // byte DMA buffer: period must fit 8 bit (PSC = 0 is fine up to 204 MHz)
    duty[0] = static_cast<uint8_t>(t0h);
    duty[1] = static_cast<uint8_t>(t1h);

    const uint32_t slot_ns = static_cast<uint32_t>(config.bit_ns) * kBitsPerLed;
    reset_leds = static_cast<uint16_t>((static_cast<uint32_t>(config.reset_us) * 1000U + slot_ns - 1U) / slot_ns + 1U);

    // Timer: 800 kHz period, output low, CCR preload so DMA writes land on the next bit.
    // An update request fires at the start of every period, a CC request at the compare match;
    // either way the value written becomes active at the next update event.
    const uint32_t ch = config.channel / 4U;
    cc_dma_bit        = update ? TIM_DIER_UDE : (TIM_DIER_CC1DE << ch);
    __HAL_TIM_SET_AUTORELOAD(config.tim, period - 1U);
    __HAL_TIM_SET_COMPARE(config.tim, config.channel, 0U);
    volatile uint32_t *ccmr = (ch < 2U) ? &tim->CCMR1 : &tim->CCMR2;
    *ccmr |= (ch % 2U == 0U) ? TIM_CCMR1_OC1PE : TIM_CCMR1_OC2PE;
    tim->EGR = TIM_EGR_UG;
    HAL_TIM_PWM_Start(config.tim, config.channel);  // HAL_ERROR if already running is fine

    // DMA: memory (8 bit) -> CCRx (16 bit, zero extended), circular, half + full transfer interrupts
    __HAL_RCC_DMA1_CLK_ENABLE();
    dma->CCR   = 0U;
    dma->CPAR  = reinterpret_cast<uint32_t>(&tim->CCR1 + ch);
    dma->CMAR  = reinterpret_cast<uint32_t>(buffer);
    dma->CNDTR = kBufLen;
    dma->CCR = DMA_CCR_DIR | DMA_CCR_MINC | DMA_CCR_PSIZE_0 | DMA_CCR_CIRC | DMA_CCR_HTIE | DMA_CCR_TCIE | DMA_CCR_PL_1;
    DMA1->IFCR = DMA_IFCR_CGIF1 << (4U * dma_index);

    instances[dma_index] = this;
    HAL_NVIC_SetPriority(dma_irq, WS2812_DMA_IRQ_PRIORITY, 0U);
    HAL_NVIC_EnableIRQ(dma_irq);

    busy  = false;
    ready = true;
    return true;
}

void Ws2812Strip::SetPixel(uint16_t index, Rgb color)
{
    if (config.pixels != nullptr && index < config.count)
        config.pixels[index] = color;
}

Rgb Ws2812Strip::GetPixel(uint16_t index) const
{
    if (config.pixels != nullptr && index < config.count)
        return config.pixels[index];
    return Rgb{};
}

void Ws2812Strip::Fill(Rgb color)
{
    if (config.pixels == nullptr)
        return;
    for (uint16_t i = 0U; i < config.count; i++)
        config.pixels[i] = color;
}

bool Ws2812Strip::Show()
{
    if (config.pixels == nullptr)
        return false;
    return Start(nullptr, 3U);
}

bool Ws2812Strip::ShowRaw(const uint8_t *wire)
{
    if (wire == nullptr)
        return false;
    return Start(wire, 3U);
}

bool Ws2812Strip::ShowSolid(Rgb color)
{
    if (!ready || busy)
        return false;  // solid[] may still be on the wire

    const uint32_t scale = static_cast<uint32_t>(config.brightness) + 1U;
    const uint8_t r      = static_cast<uint8_t>((color.r * scale) >> 8);
    const uint8_t g      = static_cast<uint8_t>((color.g * scale) >> 8);
    const uint8_t b      = static_cast<uint8_t>((color.b * scale) >> 8);
    const bool grb       = (config.order == ColorOrder::GRB);
    solid[0]             = grb ? g : r;
    solid[1]             = grb ? r : g;
    solid[2]             = b;
    return Start(solid, 0U);
}

bool Ws2812Strip::Start(const uint8_t *wire, uint8_t step)
{
    if (!ready || busy)
        return false;

    busy      = true;
    raw       = wire;
    raw_step  = step;
    sent_leds = 0U;
    EncodeHalf(&buffer[0], 0U);
    EncodeHalf(&buffer[kHalfLen], kLedsPerHalf);

    DMA1->IFCR = DMA_IFCR_CGIF1 << (4U * dma_index);
    dma->CNDTR = kBufLen;
    dma->CCR |= DMA_CCR_EN;
    SetDmaRequest(true);
    return true;
}

void Ws2812Strip::SetDmaRequest(bool enable)
{
    // TIMx->DIER is shared by every string on the timer, and Start() / Stop() run in different
    // contexts (task, this DMA IRQ, other IRQs that start frames): read-modify-write with IRQs masked.
    volatile uint32_t &dier = config.tim->Instance->DIER;
    const uint32_t primask  = __get_PRIMASK();
    __disable_irq();
    dier = enable ? (dier | cc_dma_bit) : (dier & ~cc_dma_bit);
    __set_PRIMASK(primask);
}

void Ws2812Strip::ShowBlocking()
{
    if (!ready)
        return;
    while (busy)
    {
    }
    Show();
    while (busy)
    {
    }
}

WS2812_HOT void Ws2812Strip::EncodeHalf(uint8_t *dst, uint32_t first_led)
{
    const uint32_t count = config.count;
    const uint32_t scale = static_cast<uint32_t>(config.brightness) + 1U;
    const uint32_t step  = raw_step;
    const bool grb       = (config.order == ColorOrder::GRB);
    const uint8_t d0     = duty[0];
    const uint8_t d1     = duty[1];

    for (uint32_t n = 0U; n < kLedsPerHalf; n++, dst += kBitsPerLed)
    {
        const uint32_t led = first_led + n;
        if (led >= count)
        {
            // Reset gap: CCR = 0 keeps the line low
            for (uint32_t i = 0U; i < kBitsPerLed; i++)
                dst[i] = 0U;
            continue;
        }

        uint32_t word = 0U;
        if (raw != nullptr)
        {
            const uint8_t *p = &raw[led * step];
            word             = (static_cast<uint32_t>(p[0]) << 16) | (static_cast<uint32_t>(p[1]) << 8) | p[2];
        }
        else
        {
            const Rgb px     = config.pixels[led];
            const uint32_t r = (px.r * scale) >> 8;
            const uint32_t g = (px.g * scale) >> 8;
            const uint32_t b = (px.b * scale) >> 8;
            word             = grb ? ((g << 16) | (r << 8) | b) : ((r << 16) | (g << 8) | b);
        }

        // MSB first
        for (uint32_t i = 0U; i < kBitsPerLed; i++)
        {
            dst[i] = (word & 0x800000UL) ? d1 : d0;
            word <<= 1;
        }
    }
}

void Ws2812Strip::Stop()
{
    SetDmaRequest(false);
    dma->CCR &= ~DMA_CCR_EN;
    __HAL_TIM_SET_COMPARE(config.tim, config.channel, 0U);
    busy = false;
}

WS2812_HOT void Ws2812Strip::DmaIrqHandler()
{
    const uint32_t shift = 4U * dma_index;
    const uint32_t isr   = DMA1->ISR >> shift;
    DMA1->IFCR           = DMA_IFCR_CGIF1 << shift;

    if (!busy)
        return;

    const uint32_t total = static_cast<uint32_t>(config.count) + reset_leds;

    // HT: first half has been read, TC: second half has been read.
    // Refill the finished half with the LEDs after the ones in the other half.
    if (isr & DMA_ISR_HTIF1)
    {
        sent_leds = sent_leds + kLedsPerHalf;
        if (sent_leds >= total)
        {
            Stop();
            return;
        }
        EncodeHalf(&buffer[0], sent_leds + kLedsPerHalf);
        if (kBufLen - dma->CNDTR < kHalfLen)  // DMA already wrapped into the half we were writing
            underruns = underruns + 1U;
    }
    if (isr & DMA_ISR_TCIF1)
    {
        sent_leds = sent_leds + kLedsPerHalf;
        if (sent_leds >= total)
        {
            Stop();
            return;
        }
        EncodeHalf(&buffer[kHalfLen], sent_leds + kLedsPerHalf);
        if (kBufLen - dma->CNDTR >= kHalfLen)  // DMA already went on into the half we were writing
            underruns = underruns + 1U;
    }
    if (isr & DMA_ISR_TEIF1)
        Stop();
}

WS2812_HOT void Ws2812Strip::DispatchIrq(uint8_t dma_channel)
{
    if (dma_channel < 1U || dma_channel > 7U)
        return;
    Ws2812Strip *strip = instances[dma_channel - 1U];
    if (strip != nullptr)
        strip->DmaIrqHandler();
    else
        DMA1->IFCR = DMA_IFCR_CGIF1 << (4U * (dma_channel - 1U));
}

}  // namespace Hardware

extern "C" void Ws2812_DmaIrqHandler(uint8_t dma_channel) { Hardware::Ws2812Strip::DispatchIrq(dma_channel); }

#if WS2812_OWN_DMA1_CH5_IRQ
extern "C" void DMA1_Channel5_IRQHandler(void) { Hardware::Ws2812Strip::DispatchIrq(5U); }
#endif

#if WS2812_OWN_DMA1_CH7_IRQ
extern "C" void DMA1_Channel7_IRQHandler(void) { Hardware::Ws2812Strip::DispatchIrq(7U); }
#endif
