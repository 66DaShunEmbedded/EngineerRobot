#include "pi_link/pi_link.hpp"

#include <cstring>

#include "FreeRTOS.h"
#include "pi_link/pi_link_irq.h"
#include "task.h"

extern TIM_HandleTypeDef htim4;
extern UART_HandleTypeDef huart2;

namespace Hardware
{

PiLink *PiLink::instance = nullptr;

namespace
{

/* ---- hardware / timing ---- */
constexpr uint32_t kAudioTargetHz = 36000U;
constexpr uint32_t kAudioPwmTop   = 250U;   // ARR + 1: duty 0..250, must stay <= 255 (8 bit samples)
constexpr uint32_t kAudioIrqPrio  = 0U;     // must restart the audio DMA within one sample period (28 us)
constexpr uint32_t kLinkIrqPrio   = 6U;     // RX / TX DMA + USART2: below the WS2812 refill (1)
constexpr uint32_t kRingSize      = 1024U;  // IDLE: command byte ring at the start of the stream buffer
constexpr uint32_t kRxTimeoutMs   = 500U;   // streaming but nothing received -> IDLE
constexpr uint32_t kPlayTimeoutMs = 1000U;  // playing but no packet finished (packets are <= 78 ms) -> IDLE
constexpr uint32_t kInfoIdleMs    = 100U;
constexpr uint32_t kInfoStreamMs  = 500U;
constexpr uint32_t kStatusMs      = 100U;
constexpr uint32_t kLedSlotUs     = 30U;   // one WS2812 LED on the wire (24 bits at 800 kHz)
constexpr uint32_t kLedResetUs    = 400U;  // reset gap + margin
constexpr uint32_t kMinPacket     = 512U;  // >= 2.5 ms per packet: lap counting, side ring and Poll() keep up

DMA_Channel_TypeDef *const kAudioDma = DMA1_Channel1;  // TIM4_CH1 request
DMA_Channel_TypeDef *const kRxDma    = DMA1_Channel6;  // USART2_RX
DMA_Channel_TypeDef *const kTxDma    = DMA1_Channel7;  // USART2_TX

// A|B packet buffers: A at 0, B at packet_size. In IDLE the first kRingSize bytes are the command ring.
uint8_t stream_buf[2U * PL_PACKET_MAX] __attribute__((aligned(4)));
static_assert(kRingSize <= sizeof(stream_buf), "the IDLE ring lives in the stream buffer");

uint8_t Crc8(uint8_t crc, const uint8_t *data, uint32_t len)
{
    while (len-- != 0U)
    {
        crc ^= *data++;
        for (uint32_t i = 0U; i < 8U; i++)
            crc = static_cast<uint8_t>((crc & 0x80U) != 0U ? ((crc << 1) ^ 0x07U) : (crc << 1));
    }
    return crc;
}

uint16_t Clamp16(uint32_t v) { return static_cast<uint16_t>(v > 0xFFFFU ? 0xFFFFU : v); }

/** SR then DR read clears ORE / NE / FE / IDLE. Only while no byte is expected: the DR read may eat one. */
void ClearUartErrors()
{
    (void)USART2->SR;
    (void)USART2->DR;
}

uint8_t ReadResetFlags()
{
    const uint32_t csr = RCC->CSR;
    uint8_t flags      = 0U;
    if ((csr & RCC_CSR_PINRSTF) != 0U)
        flags |= PL_RESETF_PIN;
    if ((csr & RCC_CSR_PORRSTF) != 0U)
        flags |= PL_RESETF_POR;
    if ((csr & RCC_CSR_SFTRSTF) != 0U)
        flags |= PL_RESETF_SOFT;
    if ((csr & RCC_CSR_IWDGRSTF) != 0U)
        flags |= PL_RESETF_IWDG;
    if ((csr & RCC_CSR_WWDGRSTF) != 0U)
        flags |= PL_RESETF_WWDG;
    if ((csr & RCC_CSR_LPWRRSTF) != 0U)
        flags |= PL_RESETF_LPWR;
    RCC->CSR |= RCC_CSR_RMVF;  // the next boot reports its own cause
    return flags;
}

/** Best effort per-boot nonce (free running counters + ADC noise); the Pi also watches the uptime */
uint16_t MakeBootId()
{
    uint32_t x = SysTick->VAL ^ (DWT->CYCCNT * 2654435761U) ^ (ADC1->DR << 7) ^ (HAL_GetTick() << 3);
    x ^= x >> 16;
    x *= 0x7FEB352DU;
    x ^= x >> 15;
    x *= 0x846CA68BU;
    x ^= x >> 16;
    return static_cast<uint16_t>((x & 0xFFFFU) == 0U ? 1U : x);
}

/** MCU -> Pi frame: SOF | type | len | head | data | crc8. @return frame length */
uint32_t BuildFrame(uint8_t *dst, uint8_t type, const void *head, uint8_t head_len, const void *data, uint8_t data_len)
{
    const uint32_t len = static_cast<uint32_t>(head_len) + data_len;
    dst[0]             = PL_MSG_SOF;
    dst[1]             = type;
    dst[2]             = static_cast<uint8_t>(len);
    if (head_len != 0U)
        std::memcpy(&dst[3], head, head_len);
    if (data_len != 0U)
        std::memcpy(&dst[3U + head_len], data, data_len);
    dst[3U + len] = Crc8(0U, &dst[1], len + 2U);
    return len + PL_MSG_OVERHEAD;
}

}  // namespace

PiLink::PiLink(Ws2812Strip &matrix_string) : matrix(matrix_string) {}

/* ================================================================================================= */
/* init                                                                                              */
/* ================================================================================================= */

bool PiLink::Init(CommandHandler cmd_handler, void *ctx)
{
    handler     = cmd_handler;
    handler_ctx = ctx;
    reset_flags = ReadResetFlags();
    boot_id     = MakeBootId();

    // USART2 on APB1 (36 MHz): 2 Mbaud = 36 MHz / (16 * 1.125), exact. MX_USART2_UART_Init sets it already.
    if (huart2.Init.BaudRate != PL_BAUD)
    {
        huart2.Init.BaudRate = PL_BAUD;
        if (HAL_UART_Init(&huart2) != HAL_OK)
            return false;
    }
    // No UART interrupt source: the USART2 IRQ is only pended by software (credit). RX and TX by DMA.
    USART2->CR1 &= ~(USART_CR1_PEIE | USART_CR1_TXEIE | USART_CR1_TCIE | USART_CR1_RXNEIE | USART_CR1_IDLEIE);
    USART2->CR3 &= ~USART_CR3_EIE;
    USART2->CR3 |= USART_CR3_DMAR | USART_CR3_DMAT;

    __HAL_RCC_DMA1_CLK_ENABLE();
    kTxDma->CCR  = 0U;
    kTxDma->CPAR = reinterpret_cast<uint32_t>(&USART2->DR);
    kTxDma->CCR  = DMA_CCR_DIR | DMA_CCR_MINC | DMA_CCR_TCIE | DMA_CCR_TEIE;  // memory -> DR, 8 bit, low prio
    DMA1->IFCR   = DMA_IFCR_CGIF7;

    instance = this;
    HAL_NVIC_SetPriority(USART2_IRQn, kLinkIrqPrio, 0U);
    HAL_NVIC_SetPriority(DMA1_Channel6_IRQn, kLinkIrqPrio, 0U);
    HAL_NVIC_SetPriority(DMA1_Channel7_IRQn, kLinkIrqPrio, 0U);
    HAL_NVIC_EnableIRQ(USART2_IRQn);
    HAL_NVIC_EnableIRQ(DMA1_Channel6_IRQn);
    HAL_NVIC_EnableIRQ(DMA1_Channel7_IRQn);

    InitAudio();
    EnterIdle(0U, 0U, 0U);  // command ring, blank matrix, INFO right away
    return true;
}

void PiLink::InitAudio()
{
    // Timer clock of TIM4 (APB1 timers run at 2 x PCLK1 when the APB1 prescaler is not 1)
    uint32_t clk = HAL_RCC_GetPCLK1Freq();
    if ((RCC->CFGR & RCC_CFGR_PPRE1) != RCC_CFGR_PPRE1_DIV1)
        clk *= 2U;
    uint32_t psc = (clk + (kAudioPwmTop * kAudioTargetHz) / 2U) / (kAudioPwmTop * kAudioTargetHz);
    if (psc == 0U)
        psc = 1U;
    rate_mhz = static_cast<uint32_t>((static_cast<uint64_t>(clk) * 1000U) / (psc * kAudioPwmTop));

    // PWM rate = sample rate. CCR3 preloaded: a sample written during one period plays in the next.
    __HAL_TIM_SET_PRESCALER(&htim4, psc - 1U);
    __HAL_TIM_SET_AUTORELOAD(&htim4, kAudioPwmTop - 1U);
    __HAL_TIM_SET_COMPARE(&htim4, TIM_CHANNEL_3, 0U);
    TIM4->CCR1 = kAudioPwmTop / 2U;  // CH1 has no output (CC1E = 0): its compare event paces the DMA, once a period
    TIM4->CCMR2 |= TIM_CCMR2_OC3PE;
    TIM4->EGR = TIM_EGR_UG;
    HAL_TIM_PWM_Start(&htim4, TIM_CHANNEL_3);

    // memory (8 bit duty) -> CCR3 (16 bit, zero extended), one transfer per period, TC = packet done
    kAudioDma->CCR  = 0U;
    kAudioDma->CPAR = reinterpret_cast<uint32_t>(&TIM4->CCR3);
    kAudioDma->CCR  = DMA_CCR_DIR | DMA_CCR_MINC | DMA_CCR_PSIZE_0 | DMA_CCR_TCIE | DMA_CCR_PL_1 | DMA_CCR_PL_0;
    DMA1->IFCR      = DMA_IFCR_CGIF1;
    HAL_NVIC_SetPriority(DMA1_Channel1_IRQn, kAudioIrqPrio, 0U);
    HAL_NVIC_EnableIRQ(DMA1_Channel1_IRQn);
}

void PiLink::StopAudio()
{
    TIM4->DIER &= ~TIM_DIER_CC1DE;
    kAudioDma->CCR &= ~DMA_CCR_EN;
    TIM4->CCR3 = 0U;  // buzzer off from the next period on
}

/* ================================================================================================= */
/* RX                                                                                                */
/* ================================================================================================= */

void PiLink::StartRxRing()
{
    kRxDma->CCR   = 0U;
    kRxDma->CPAR  = reinterpret_cast<uint32_t>(&USART2->DR);
    kRxDma->CMAR  = reinterpret_cast<uint32_t>(stream_buf);
    kRxDma->CNDTR = kRingSize;
    kRxDma->CCR   = DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_PL_0;  // no interrupt: Poll() follows CNDTR
    DMA1->IFCR    = DMA_IFCR_CGIF6;
    ClearUartErrors();
    ring_tail = 0U;
    parse     = Parse::Sof0;
    kRxDma->CCR |= DMA_CCR_EN;
}

void PiLink::StartRxStream()
{
    kRxDma->CCR   = 0U;
    kRxDma->CPAR  = reinterpret_cast<uint32_t>(&USART2->DR);
    kRxDma->CMAR  = reinterpret_cast<uint32_t>(stream_buf);
    kRxDma->CNDTR = 2U * packet_size;
    kRxDma->CCR   = DMA_CCR_MINC | DMA_CCR_CIRC | DMA_CCR_TCIE | DMA_CCR_TEIE | DMA_CCR_PL_0;
    DMA1->IFCR    = DMA_IFCR_CGIF6;
    rx_laps       = 0U;
    ClearUartErrors();  // the Pi sends nothing between STREAM_START and our ACK
    kRxDma->CCR |= DMA_CCR_EN;
}

/** Total bytes received since StartRxStream() (task and audio IRQ) */
uint32_t PiLink::ReceivedBytes() const
{
    const uint32_t round   = 2U * packet_size;
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t left = kRxDma->CNDTR;
    const bool wrapped  = (DMA1->ISR & DMA_ISR_TCIF6) != 0U;  // round done, IRQ not served yet
    uint32_t laps       = rx_laps;
    __set_PRIMASK(primask);

    if (wrapped && left > round / 2U)
        laps++;
    return laps * round + (round - left);
}

const uint8_t *PiLink::Buffer(uint32_t seq) const { return &stream_buf[(seq & 1U) * packet_size]; }

/* ================================================================================================= */
/* stream state machine                                                                              */
/* ================================================================================================= */

void PiLink::EnterIdle(uint8_t reason, uint16_t a, uint16_t b)
{
    state = PL_STATE_IDLE;  // the audio IRQ ignores TC and start requests from here on
    StopAudio();
    start_pending = false;
    status_force  = false;
    reset_cause   = 0U;
    side_tail     = side_head;  // side commands of the old stream: the Pi repeats what matters
    blank_pending = true;       // the matrix may still show (or be sending) a frame of the old stream
    StartRxRing();

    if (reason != 0U)
    {
        if (reason != PL_RESET_END)
            rx_errors++;
        PlReset msg{};
        msg.reason = reason;
        msg.a      = a;
        msg.b      = b;
        Send(PL_MSG_RESET, &msg, sizeof(msg));
    }
    last_info_tick = HAL_GetTick() - kInfoIdleMs;  // INFO on the next Poll(): "waiting for STREAM_START"
}

void PiLink::Abort(uint8_t reason)
{
    if (state != PL_STATE_IDLE)
        EnterIdle(reason, 0U, 0U);
}

void PiLink::StartStream(const PlStreamStart &cfg)
{
    const uint32_t matrix_bytes = static_cast<uint32_t>(matrix.Count()) * 3U;
    const uint32_t size         = PL_PKT_HDR_SIZE + cfg.side_max + cfg.led_bytes + cfg.audio_samples;
    // a frame must be off the wire before its buffer is handed back, i.e. within one packet of audio
    const uint64_t packet_us = (static_cast<uint64_t>(cfg.audio_samples) * 1000000000ULL) / rate_mhz;
    const uint32_t frame_us  = matrix.Count() * kLedSlotUs + kLedResetUs;

    const bool ok = cfg.magic == PL_STREAM_MAGIC && (cfg.led_bytes == 0U || cfg.led_bytes == matrix_bytes) &&
                    cfg.audio_samples >= 16U && cfg.side_max <= PL_SIDE_MAX && cfg.packet_size == size &&
                    size >= kMinPacket && size <= PL_PACKET_MAX && (cfg.led_bytes == 0U || packet_us >= frame_us);
    if (!ok)
    {
        PlReset msg{};
        msg.reason = PL_RESET_CONFIG;
        msg.a      = cfg.packet_size;
        msg.b      = cfg.led_bytes;
        Send(PL_MSG_RESET, &msg, sizeof(msg));
        rx_errors++;
        return;
    }

    packet_size   = cfg.packet_size;
    led_bytes     = cfg.led_bytes;
    audio_len     = cfg.audio_samples;
    side_max      = cfg.side_max;
    play_seq      = 0U;
    reported_seq  = 0U;
    underruns     = 0U;
    matrix_skips  = 0U;
    reset_cause   = 0U;
    start_pending = false;
    status_force  = false;
    side_tail     = side_head;
    blank_pending = false;
    StartRxStream();  // before the ACK: the Pi starts sending as soon as it sees it

    last_rx_bytes    = 0U;
    last_rx_tick     = HAL_GetTick();
    last_status_tick = last_rx_tick;
    last_seq_seen    = 0U;
    last_seq_tick    = last_rx_tick;
    state            = PL_STATE_BUFFER;

    PlAck ack{};
    ack.packet_size   = packet_size;
    ack.led_bytes     = led_bytes;
    ack.audio_samples = audio_len;
    ack.side_max      = side_max;
    ack.pwm_top       = static_cast<uint8_t>(kAudioPwmTop);
    ack.rate_mhz      = rate_mhz;
    Send(PL_MSG_ACK, &ack, sizeof(ack));
}

/** Start audio + LED frame of packet `seq`. Audio IRQ, or the task while the audio is stopped (BUFFER). */
bool PiLink::StartPacket(uint32_t seq)
{
    const uint8_t *pkt = Buffer(seq);
    if (pkt[0] != PL_PKT_HDR0 || pkt[1] != PL_PKT_HDR1 ||
        static_cast<uint32_t>(pkt[2] | (pkt[3] << 8)) != (seq & 0xFFFFU))
    {
        StopAudio();
        reset_cause = PL_RESET_HEADER;  // lost sync
        return false;
    }

    // Audio first: it is the clock
    kAudioDma->CCR &= ~DMA_CCR_EN;
    kAudioDma->CMAR  = reinterpret_cast<uint32_t>(pkt + PL_PKT_HDR_SIZE + side_max + led_bytes);
    kAudioDma->CNDTR = audio_len;
    DMA1->IFCR       = DMA_IFCR_CGIF1;
    kAudioDma->CCR |= DMA_CCR_EN;
    TIM4->DIER |= TIM_DIER_CC1DE;

    const uint8_t side_len = pkt[5];
    if (side_len != 0U && side_len <= side_max)
        PushSide(pkt + PL_PKT_HDR_SIZE, side_len);

    // The LED bytes are read within one frame time (checked in StartStream); this buffer is not refilled
    // before its audio is done
    if ((pkt[4] & PL_PKT_FLAG_FRAME) != 0U && led_bytes != 0U && !matrix.ShowRaw(pkt + PL_PKT_HDR_SIZE + side_max))
        matrix_skips = static_cast<uint8_t>(matrix_skips + 1U);
    return true;
}

void PiLink::Poll()
{
    const uint32_t now = HAL_GetTick();
    if (state == PL_STATE_IDLE)
        PollIdle();
    else
        PollStream(now);

    if (state == PL_STATE_IDLE && blank_pending && matrix.ShowSolid(Rgb{}))
        blank_pending = false;

    const uint32_t info_ms = (state == PL_STATE_IDLE) ? kInfoIdleMs : kInfoStreamMs;
    if (now - last_info_tick >= info_ms)
    {
        last_info_tick = now;
        SendInfo();
    }
}

void PiLink::PollIdle()
{
    // Errors: count only. The DMA's next DR read finishes the SR + DR clear sequence, and a broken byte
    // only spoils the frame it is in (CRC).
    const bool err = (USART2->SR & (USART_SR_ORE | USART_SR_FE | USART_SR_NE)) != 0U;
    if (err && !uart_err_seen)
        rx_errors++;
    uart_err_seen = err;

    if ((kRxDma->CCR & DMA_CCR_EN) == 0U)  // a DMA transfer error disables the channel: listen again
    {
        rx_errors++;
        StartRxRing();
        return;
    }

    const uint32_t head = (kRingSize - kRxDma->CNDTR) % kRingSize;
    while (ring_tail != head && state == PL_STATE_IDLE)  // STREAM_START: the rest of the ring is dropped
    {
        const uint8_t byte = stream_buf[ring_tail];
        ring_tail          = (ring_tail + 1U) % kRingSize;
        ParseByte(byte);
    }
}

void PiLink::PollStream(uint32_t now)
{
    const uint8_t cause = reset_cause;
    if (cause != 0U)
    {
        EnterIdle(cause, 0U, 0U);
        return;
    }
    const uint32_t sr = USART2->SR;
    if ((sr & USART_SR_ORE) != 0U)
    {
        EnterIdle(PL_RESET_UART, 0U, 0U);  // a lost byte breaks the A|B alignment
        return;
    }
    // FE / NE: the (maybe broken) byte was stored, alignment is fine, the header check catches the rest
    const bool err = (sr & (USART_SR_FE | USART_SR_NE)) != 0U;
    if (err && !uart_err_seen)
        rx_errors++;
    uart_err_seen = err;

    const uint32_t received = ReceivedBytes();
    if (received != last_rx_bytes)
    {
        last_rx_bytes = received;
        last_rx_tick  = now;
    }
    else if (state == PL_STATE_BUFFER && now - last_rx_tick >= kRxTimeoutMs)
    {
        EnterIdle(PL_RESET_TIMEOUT, 0U, 0U);
        return;
    }

    // Byte counts compare modulo 2^32 (they wrap after ~14 h of streaming). `received` is read before
    // play_seq: a credit given in between only makes the limit larger, never a false overrun.
    const uint32_t seq = play_seq;
    if (seq != last_seq_seen)
    {
        last_seq_seen = seq;
        last_seq_tick = now;
    }
    else if (state == PL_STATE_PLAY && now - last_seq_tick >= kPlayTimeoutMs)
    {
        EnterIdle(PL_RESET_TIMEOUT, 1U, 0U);  // no credit while playing: the audio DMA stopped
        return;
    }
    if (static_cast<int32_t>(received - (seq + 2U) * packet_size) > 0)  // the Pi wrote into the playing buffer
    {
        EnterIdle(PL_RESET_OVERRUN, 0U, 0U);
        return;
    }

    // BUFFER -> PLAY: the audio IRQ does the start (it owns StartPacket), the task only asks for it.
    // play_seq is stable in BUFFER (the audio DMA is stopped), so this read is not stale.
    if (state == PL_STATE_BUFFER && !start_pending &&
        static_cast<int32_t>(received - (play_seq + 1U) * packet_size) >= 0)
    {
        start_pending = true;
        NVIC_SetPendingIRQ(DMA1_Channel1_IRQn);
    }

    ProcessSide();

    if (now - last_status_tick >= kStatusMs)
    {
        last_status_tick = now;
        SendStatus();
    }
}

/* ================================================================================================= */
/* commands                                                                                          */
/* ================================================================================================= */

void PiLink::ParseByte(uint8_t byte)
{
    switch (parse)
    {
        case Parse::Sof0:
            if (byte == PL_CMD_SOF0)
                parse = Parse::Sof1;
            break;
        case Parse::Sof1:
            parse = (byte == PL_CMD_SOF1) ? Parse::Type : ((byte == PL_CMD_SOF0) ? Parse::Sof1 : Parse::Sof0);
            break;
        case Parse::Type:
            cmd_type = byte;
            parse    = Parse::Len;
            break;
        case Parse::Len:
            if (byte > PL_CMD_MAX_PAYLOAD)
            {
                rx_errors++;
                parse = Parse::Sof0;
                break;
            }
            cmd_len = byte;
            cmd_pos = 0U;
            parse   = (byte == 0U) ? Parse::Crc : Parse::Payload;
            break;
        case Parse::Payload:
            cmd_buf[cmd_pos++] = byte;
            if (cmd_pos >= cmd_len)
                parse = Parse::Crc;
            break;
        case Parse::Crc:
        {
            parse       = Parse::Sof0;
            uint8_t crc = Crc8(0U, &cmd_type, 1U);
            crc         = Crc8(crc, &cmd_len, 1U);
            crc         = Crc8(crc, cmd_buf, cmd_len);
            if (crc == byte)
                HandleCommand(cmd_type, cmd_buf, cmd_len);
            else
                rx_errors++;
            break;
        }
    }
}

void PiLink::HandleCommand(uint8_t type, const uint8_t *payload, uint8_t len)
{
    if (type == PL_CMD_STREAM_START)
    {
        if (state == PL_STATE_IDLE && len == sizeof(PlStreamStart))
        {
            PlStreamStart cfg;
            std::memcpy(&cfg, payload, sizeof(cfg));
            StartStream(cfg);
        }
        return;
    }
    cmd_count++;
    if (handler != nullptr)
        handler(handler_ctx, type, payload, len);
}

void PiLink::PushSide(const uint8_t *data, uint8_t len)
{
    const uint32_t head = side_head;
    if (kSideSize - (head - side_tail) < static_cast<uint32_t>(len) + 1U)
        return;  // full: dropped, the Pi repeats the configuration
    side_ring[head & (kSideSize - 1U)] = len;
    for (uint32_t i = 0U; i < len; i++)
        side_ring[(head + 1U + i) & (kSideSize - 1U)] = data[i];
    side_head = head + 1U + len;  // publish
}

void PiLink::ProcessSide()
{
    while (side_tail != side_head && state != PL_STATE_IDLE)
    {
        const uint32_t tail = side_tail;
        const uint32_t len  = side_ring[tail & (kSideSize - 1U)];
        parse               = Parse::Sof0;  // a frame never spans two packets
        for (uint32_t i = 0U; i < len; i++)
            ParseByte(side_ring[(tail + 1U + i) & (kSideSize - 1U)]);
        side_tail = tail + 1U + len;
    }
}

/* ================================================================================================= */
/* TX                                                                                                */
/* ================================================================================================= */

bool PiLink::Send(uint8_t type, const void *payload, uint8_t len) { return Send(type, payload, len, nullptr, 0U); }

bool PiLink::Send(uint8_t type, const void *head, uint8_t head_len, const void *data, uint8_t data_len)
{
    if (static_cast<uint32_t>(head_len) + data_len > PL_MSG_MAX_PAYLOAD)
        return false;
    uint8_t frame[PL_MSG_OVERHEAD + PL_MSG_MAX_PAYLOAD];
    const uint32_t n = BuildFrame(frame, type, head, head_len, data, data_len);

    taskENTER_CRITICAL();  // masks the link IRQs (prio 6): TX ring + DMA state
    const bool ok = TxPush(frame, n);
    KickTx();
    taskEXIT_CRITICAL();
    return ok;
}

uint32_t PiLink::TxFree() const { return kTxSize - (tx_head - tx_tail); }

bool PiLink::TxPush(const uint8_t *data, uint32_t len)
{
    const uint32_t head = tx_head;
    if (kTxSize - (head - tx_tail) < len)
        return false;
    for (uint32_t i = 0U; i < len; i++)
        tx_ring[(head + i) & (kTxSize - 1U)] = data[i];
    tx_head = head + len;
    return true;
}

void PiLink::KickTx()
{
    if (tx_chunk != 0U)
        return;  // a transfer is running, its IRQ continues
    const uint32_t tail    = tx_tail;
    const uint32_t pending = tx_head - tail;
    if (pending == 0U)
        return;
    const uint32_t start = tail & (kTxSize - 1U);
    const uint32_t chunk = (pending < kTxSize - start) ? pending : (kTxSize - start);  // up to the ring end
    tx_chunk             = chunk;
    kTxDma->CCR &= ~DMA_CCR_EN;
    kTxDma->CMAR  = reinterpret_cast<uint32_t>(&tx_ring[start]);
    kTxDma->CNDTR = chunk;
    DMA1->IFCR    = DMA_IFCR_CGIF7;
    kTxDma->CCR |= DMA_CCR_EN;
}

void PiLink::SendInfo()
{
    PlInfo info{};
    info.proto           = PL_PROTO_VERSION;
    info.state           = state;
    info.boot_id         = boot_id;
    info.uptime_ms       = HAL_GetTick();
    info.reset_flags     = reset_flags;
    info.power_state     = telemetry.power_state;
    info.vin_mv          = telemetry.vin_mv;
    info.max_packet      = PL_PACKET_MAX;
    info.side_max        = PL_SIDE_MAX;
    info.pwm_top         = static_cast<uint8_t>(kAudioPwmTop);
    info.rate_mhz        = rate_mhz;
    info.matrix_leds     = matrix.Count();
    info.strip_leds      = telemetry.strip_leds;
    info.strip_crc       = telemetry.strip_crc;
    info.rx_errors       = rx_errors;
    info.audio_underruns = Clamp16(underruns_total);
    info.led_underruns   = Clamp16(telemetry.led_underruns + matrix.UnderrunCount());
    info.cmd_count       = cmd_count;
    info.cpu_permille    = telemetry.cpu_permille;
    info.power_events    = telemetry.power_events;
    info.vars_count      = telemetry.vars_count;
    info.vars_sig        = telemetry.vars_sig;
    info.logs_dropped    = telemetry.logs_dropped;
    Send(PL_MSG_INFO, &info, sizeof(info));
}

/** Keep-alive STATUS (task). Built by the link IRQ like every credit, so they leave in order: a STATUS
 *  built here could carry an older count than a credit sent while it was being queued. */
void PiLink::SendStatus()
{
    status_force = true;
    NVIC_SetPendingIRQ(USART2_IRQn);
}

/* ================================================================================================= */
/* interrupts                                                                                        */
/* ================================================================================================= */

/**
 * Audio DMA IRQ (prio 0): end of a packet's audio (TC), or a start request from Poll() (pended by
 * software in BUFFER). The only context that starts packets, so StartPacket never runs twice at once.
 */
void PiLink::AudioDmaIrq()
{
    const uint32_t isr = DMA1->ISR & (DMA_ISR_GIF1 | DMA_ISR_TCIF1 | DMA_ISR_HTIF1 | DMA_ISR_TEIF1);
    DMA1->IFCR         = isr;  // IFCR bits line up with ISR bits
    if ((isr & DMA_ISR_TCIF1) != 0U && state == PL_STATE_PLAY)
        PacketDone();
    if (start_pending)
    {
        start_pending = false;
        if (state == PL_STATE_BUFFER && reset_cause == 0U &&
            static_cast<int32_t>(ReceivedBytes() - (play_seq + 1U) * packet_size) >= 0)
        {
            state = PL_STATE_PLAY;
            StartPacket(play_seq);  // a bad header stops the audio and sets reset_cause
        }
    }
}

/** The playing packet's audio is done: hand the buffer back and start the other one */
void PiLink::PacketDone()
{
    const uint32_t done = play_seq;
    const bool end      = (Buffer(done)[4] & PL_PKT_FLAG_END) != 0U;
    const uint32_t next = done + 1U;
    play_seq            = next;       // the finished buffer is free: credit for the Pi
    NVIC_SetPendingIRQ(USART2_IRQn);  // the link IRQ sends STATUS right away

    if (end)
    {
        StopAudio();
        state       = PL_STATE_BUFFER;
        reset_cause = PL_RESET_END;  // Poll() goes back to IDLE
        return;
    }
    if (static_cast<int32_t>(ReceivedBytes() - (next + 1U) * packet_size) >= 0)
    {
        StartPacket(next);
    }
    else
    {
        StopAudio();  // the other buffer is not complete yet
        underruns       = underruns + 1U;
        underruns_total = underruns_total + 1U;
        state           = PL_STATE_BUFFER;
    }
}

void PiLink::RxDmaIrq()
{
    // Flag clear + lap count as one step: ReceivedBytes() (also called from the prio 0 audio IRQ) adds a
    // lap while TCIF6 is still set, so both must change together
    const uint32_t primask = __get_PRIMASK();
    __disable_irq();
    const uint32_t isr = DMA1->ISR;
    if ((isr & DMA_ISR_TCIF6) != 0U)
    {
        DMA1->IFCR = DMA_IFCR_CTCIF6;
        rx_laps    = rx_laps + 1U;
    }
    if ((isr & DMA_ISR_TEIF6) != 0U && state != PL_STATE_IDLE)
        reset_cause = PL_RESET_UART;  // the channel stopped: Poll() resyncs
    DMA1->IFCR = DMA_IFCR_CGIF6;
    __set_PRIMASK(primask);
}

void PiLink::TxDmaIrq()
{
    const uint32_t isr = DMA1->ISR & (DMA_ISR_GIF7 | DMA_ISR_TCIF7 | DMA_ISR_HTIF7 | DMA_ISR_TEIF7);
    DMA1->IFCR         = isr;  // clear what was seen, nothing that arrived after the read
    if ((isr & (DMA_ISR_TCIF7 | DMA_ISR_TEIF7)) != 0U)
    {
        kTxDma->CCR &= ~DMA_CCR_EN;
        tx_tail  = tx_tail + tx_chunk;
        tx_chunk = 0U;
        KickTx();
    }
    TrySendCredit();  // a STATUS that did not fit into the ring before
}

/** Pended by the audio IRQ (credit) and by SendStatus() (keep-alive) */
void PiLink::UartIrq() { TrySendCredit(); }

/** Link IRQ context only (USART2 / TX DMA IRQs share a priority, so no lock is needed) */
void PiLink::TrySendCredit()
{
    if (state == PL_STATE_IDLE)
    {
        status_force = false;
        return;
    }
    const uint32_t seq = play_seq;
    if (seq == reported_seq && !status_force)
        return;

    PlStatus st{};
    st.consumed     = static_cast<uint16_t>(seq);
    st.underruns    = Clamp16(underruns);
    st.state        = state;
    st.matrix_skips = matrix_skips;
    uint8_t frame[PL_MSG_OVERHEAD + sizeof(PlStatus)];
    const uint32_t n = BuildFrame(frame, PL_MSG_STATUS, &st, sizeof(st), nullptr, 0U);
    if (TxPush(frame, n))  // ring full: retried when the TX DMA frees space
    {
        reported_seq = seq;
        status_force = false;
        KickTx();
    }
}

}  // namespace Hardware

extern "C" void PiLink_AudioDmaIrq(void)
{
    if (Hardware::PiLink::instance != nullptr)
        Hardware::PiLink::instance->AudioDmaIrq();
    else
        DMA1->IFCR = DMA_IFCR_CGIF1;
}

extern "C" void PiLink_RxDmaIrq(void)
{
    if (Hardware::PiLink::instance != nullptr)
        Hardware::PiLink::instance->RxDmaIrq();
    else
        DMA1->IFCR = DMA_IFCR_CGIF6;
}

extern "C" void PiLink_TxDmaIrq(void)
{
    if (Hardware::PiLink::instance != nullptr)
        Hardware::PiLink::instance->TxDmaIrq();
    else
        DMA1->IFCR = DMA_IFCR_CGIF7;
}

extern "C" void PiLink_UartIrq(void)
{
    if (Hardware::PiLink::instance != nullptr)
        Hardware::PiLink::instance->UartIrq();
}
