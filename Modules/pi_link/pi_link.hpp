/*
 * Raspberry Pi link: media stream (WS2812 matrix frames + PWM audio), commands and debug data over one
 * UART. Wire format: pi_link_protocol.h. Grown out of led_test_er/Core/Src/stream_test.cpp.
 *
 *   PA3 USART2_RX : from the Pi -> DMA1_Channel6. IDLE: circular byte ring parsed for command frames.
 *                   Streaming: circular over the A|B packet buffers, the hardware switches A -> B -> A.
 *   PA2 USART2_TX : to the Pi <- DMA1_Channel7 from a ring, one DMA transfer per contiguous chunk
 *   PB8 TIM4_CH3  : buzzer, PWM audio. DMA1_Channel1, paced by the TIM4_CH1 compare event (CH1 has no
 *                   output), writes one sample per PWM period from the playing buffer into CCR3.
 *   PA1 TIM2_CH2  : WS2812 matrix, ShowRaw() straight from the playing buffer (ws2812 lib, DMA1_Channel2
 *                   paced by TIM2_UP)
 *
 * Double buffer: one packet = one video frame + the audio that plays during it (+ a small side area for
 * commands). While A plays, B is received. There is no other frame buffer: the audio DMA and the WS2812
 * DMA read straight out of A / B. The audio DMA is the clock: when the audio of one buffer is done, the
 * audio and the LED frame of the other buffer start in the same IRQ (A/V sync), and the finished buffer is
 * reported to the Pi as free (credit). The Pi therefore runs exactly one packet ahead.
 *
 * Contexts (none of the IRQs calls FreeRTOS):
 *   DMA1_Channel1 IRQ, prio 0 : end of a packet's audio -> credit, start the next packet (audio + frame).
 *                               The only place packets start: Poll() pends it to leave BUFFER.
 *   DMA1_Channel6 IRQ, prio 6 : counts RX rounds over A|B
 *   DMA1_Channel7 IRQ, prio 6 : TX chunk done -> next chunk
 *   USART2 IRQ,        prio 6 : no UART interrupt is enabled; pended to send STATUS (credit / keep-alive),
 *                               so every STATUS is built in one context and leaves in order
 *   Poll(), task              : commands, stream start / stop, timeouts, INFO / STATUS keep-alive
 * The WS2812 DMA IRQs run at prio 1 (WS2812_DMA_IRQ_PRIORITY), between audio and link.
 *
 * CPU: the data path is all DMA. Per packet: one audio IRQ, one STATUS (one TX DMA IRQ), and the WS2812
 * refill IRQs of the matrix only when the packet carries a new frame (PL_PKT_FLAG_FRAME).
 */

#pragma once

#include <cstdint>

#include "pi_link/pi_link_protocol.h"
#include "stm32f1xx_hal.h"
#include "ws2812/ws2812_strip.hpp"

namespace Hardware
{

class PiLink
{
   public:
    /** Command frame from the Pi (anything but STREAM_START), called from Poll() */
    using CommandHandler = void (*)(void *ctx, uint8_t type, const uint8_t *payload, uint8_t len);

    /** Values owned by the application, reported in INFO */
    struct Telemetry
    {
        uint8_t power_state    = PL_POWER_OFF;
        uint8_t power_events   = 0U;
        uint16_t vin_mv        = 0U;
        uint16_t strip_leds    = 0U;
        uint16_t strip_crc     = 0U;
        uint16_t led_underruns = 0U;  // WS2812 strings other than the matrix
        uint16_t cpu_permille  = 0U;
        uint8_t vars_count     = 0U;
        uint16_t vars_sig      = 0U;
        uint16_t logs_dropped  = 0U;
    };

    /** @param matrix ShowRaw()-only WS2812 string of the matrix */
    explicit PiLink(Ws2812Strip &matrix);

    /**
     * USART2 2 Mbaud RX / TX DMA, TIM4 audio PWM + DMA, starts in IDLE. Call once, from the task,
     * after matrix.Init(). @return false if the UART could not be configured
     */
    bool Init(CommandHandler handler, void *ctx);
    /** Task context, every few ms (<= 10): commands, stream state machine, keep-alive messages */
    void Poll();
    /** Drop the stream (e.g. input power failed): audio off, back to IDLE, RESET(reason) to the Pi */
    void Abort(uint8_t reason);

    /** Queue a message to the Pi (task context, not from ISRs). @return false if the TX ring is full */
    bool Send(uint8_t type, const void *payload, uint8_t len);
    /** Same, with the payload in two parts (header + data) */
    bool Send(uint8_t type, const void *head, uint8_t head_len, const void *data, uint8_t data_len);
    /** Free bytes in the TX ring */
    uint32_t TxFree() const;

    Telemetry &Telem() { return telemetry; }
    uint8_t State() const { return state; }
    /** PL_STATE_* as a variable, for Debug::Watch() */
    const volatile uint8_t *StateVar() const { return &state; }
    /** PL_RESETF_* of this boot */
    uint8_t ResetFlags() const { return reset_flags; }
    uint32_t AudioRateMilliHz() const { return rate_mhz; }

    // Interrupt entries (stm32f1xx_it.c -> pi_link_irq.h)
    void AudioDmaIrq();
    void RxDmaIrq();
    void TxDmaIrq();
    void UartIrq();

    static PiLink *instance;

   private:
    enum class Parse : uint8_t
    {
        Sof0,
        Sof1,
        Type,
        Len,
        Payload,
        Crc,
    };

    // audio
    void InitAudio();
    void StopAudio();
    // RX
    void StartRxRing();
    void StartRxStream();
    uint32_t ReceivedBytes() const;
    const uint8_t *Buffer(uint32_t seq) const;
    // stream
    void EnterIdle(uint8_t reason, uint16_t a, uint16_t b);
    void StartStream(const PlStreamStart &cfg);
    bool StartPacket(uint32_t seq);  // audio IRQ context only
    void PacketDone();               // audio IRQ context only
    void PollIdle();
    void PollStream(uint32_t now);
    void TrySendCredit();  // link IRQ context (USART2 / TX DMA, same priority)
    // commands
    void ParseByte(uint8_t byte);
    void HandleCommand(uint8_t type, const uint8_t *payload, uint8_t len);
    void PushSide(const uint8_t *data, uint8_t len);
    void ProcessSide();
    // TX (TxPush / KickTx with the link IRQs masked)
    bool TxPush(const uint8_t *data, uint32_t len);
    void KickTx();
    void SendInfo();
    void SendStatus();

    static constexpr uint32_t kTxSize   = 512U;  // power of two
    static constexpr uint32_t kSideSize = 128U;  // power of two, > a few packets' side areas

    Ws2812Strip &matrix;
    CommandHandler handler = nullptr;
    void *handler_ctx      = nullptr;
    Telemetry telemetry;

    // stream session (fixed while streaming)
    uint16_t packet_size = 0U;
    uint16_t led_bytes   = 0U;
    uint16_t audio_len   = 0U;
    uint8_t side_max     = 0U;
    uint32_t rate_mhz    = 0U;

    volatile uint8_t state            = PL_STATE_IDLE;
    volatile uint8_t reset_cause      = 0U;  // != 0: Poll() drops the stream (set from IRQs)
    volatile uint8_t matrix_skips     = 0U;
    volatile bool start_pending       = false;  // Poll() -> audio IRQ: start play_seq (BUFFER -> PLAY)
    volatile bool status_force        = false;  // Poll() -> link IRQ: send STATUS even without a new credit
    volatile uint32_t rx_laps         = 0U;  // completed A|B rounds of the RX DMA
    volatile uint32_t play_seq        = 0U;  // packets fully played == credits given back
    volatile uint32_t underruns       = 0U;  // this stream
    volatile uint32_t underruns_total = 0U;
    uint32_t reported_seq             = 0U;  // last credit sent (USART2 IRQ)

    // RX bookkeeping (task)
    uint32_t ring_tail     = 0U;
    uint32_t last_rx_bytes = 0U;
    uint32_t last_rx_tick  = 0U;
    uint32_t last_seq_seen = 0U;  // credit watchdog while playing
    uint32_t last_seq_tick = 0U;
    uint16_t rx_errors     = 0U;
    uint16_t cmd_count     = 0U;
    bool blank_pending     = false;
    bool uart_err_seen     = false;  // count UART errors once, not on every poll while the flag is up

    // command parser (task)
    Parse parse                         = Parse::Sof0;
    uint8_t cmd_type                    = 0U;
    uint8_t cmd_len                     = 0U;
    uint8_t cmd_pos                     = 0U;
    uint8_t cmd_buf[PL_CMD_MAX_PAYLOAD] = {};

    // side areas of started packets: producer StartPacket(), consumer Poll(). Entries: len, bytes
    uint8_t side_ring[kSideSize] = {};
    volatile uint32_t side_head  = 0U;
    volatile uint32_t side_tail  = 0U;

    // TX ring: producers Send() (task, critical section) and the USART2 IRQ, consumer the TX DMA
    uint8_t tx_ring[kTxSize] = {};
    volatile uint32_t tx_head  = 0U;
    volatile uint32_t tx_tail  = 0U;
    volatile uint32_t tx_chunk = 0U;  // bytes of the running DMA transfer, 0 = idle

    // keep-alive
    uint32_t last_info_tick   = 0U;
    uint32_t last_status_tick = 0U;

    uint16_t boot_id    = 0U;
    uint8_t reset_flags = 0U;
};

}  // namespace Hardware
