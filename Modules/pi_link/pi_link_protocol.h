/*
 * Raspberry Pi <-> MCU link protocol.
 *
 * Physical: USART2 (PA2 TX / PA3 RX) <-> CH340 <-> USB <-> Raspberry Pi, 2 Mbaud 8N1, no flow control.
 * Must match pi/erlink/protocol.py. PL_PROTO_VERSION is reported in INFO and checked by the Pi.
 * All multi-byte fields are little endian. crc8 = CRC-8/SMBUS (poly 0x07, init 0x00).
 *
 * ---- MCU states ---------------------------------------------------------------------------------
 *   IDLE   : no stream. RX is a byte ring parsed for command frames. INFO every 100 ms.
 *   BUFFER : stream configured, waiting until the next packet is complete.
 *   PLAY   : a packet is playing (audio DMA running).
 *
 * ---- Pi -> MCU: command frame --------------------------------------------------------------------
 *     'E' 'R' | type u8 | len u8 | payload[len] | crc8 over (type, len, payload)
 *   In IDLE the frames are sent on their own. While streaming they travel in the side area of the
 *   packets (a frame never spans two packets).
 *
 * ---- Pi -> MCU: stream packet (BUFFER / PLAY) ----------------------------------------------------
 *     0xA5 0x5A | seq u16 | flags u8 | side_len u8 | side[side_max] | led[led_bytes] | audio[audio_samples]
 *   - Fixed size for the whole stream: packet_size = 6 + side_max + led_bytes + audio_samples.
 *   - led[]   : WS2812 bytes of the matrix in wire order (GRB, wiring order, brightness applied).
 *   - audio[] : PWM duty per sample, 0..pwm_top (0 = buzzer off), at rate_mhz / 1000 Hz.
 *   - The MCU has two packet buffers (A / B); the RX DMA runs circular over A|B. The Pi may send packet
 *     `seq` only when seq < consumed + 2 (consumed from STATUS), so it runs exactly one packet ahead.
 *   - Audio and the matrix frame of a packet start in the same IRQ: one packet = one video frame.
 *   - The stream ends with a packet flagged END (MCU returns to IDLE after playing it), when nothing
 *     arrives for 500 ms, or on an error (RESET is sent, then INFO again).
 *
 * ---- MCU -> Pi: message --------------------------------------------------------------------------
 *     0xA5 | type u8 | len u8 | payload[len] | crc8 over (type, len, payload)
 *   INFO   : capabilities + state + telemetry. Every 100 ms in IDLE, every 500 ms while streaming.
 *            A new boot_id means the MCU was (re)started: the Pi plays the startup sound.
 *   ACK    : STREAM_START accepted, the MCU waits for packet 0.
 *   STATUS : consumed packets (credit). Sent the moment a buffer is free, and every 100 ms.
 *   RESET  : the stream was dropped (reason), the MCU is IDLE again.
 *   EVENT  : something happened (power state change).
 *   TASKS  : FreeRTOS task stack high water marks + CPU usage, every 2 s.
 *
 * ---- debug channel (for the web page) ------------------------------------------------------------
 *   Watch variables (Modules/debug/debug.hpp, Debug::Watch("name", &var)) are sampled by the MCU and
 *   sent as VARS every `period` ms (PL_CMD_DEBUG, default 100 ms). Their names / types are sent as
 *   VAR_DESC when the Pi asks (PL_CMD_DEBUG flag), e.g. when INFO.vars_sig changed.
 *   Debug::Log() lines are sent as LOG.
 */

#ifndef PI_LINK_PROTOCOL_H
#define PI_LINK_PROTOCOL_H

#include <stdint.h>

#define PL_PROTO_VERSION 1U
#define PL_BAUD          2000000U

/* ---- buffers (MCU side limits, reported in INFO) ---- */
#define PL_PACKET_MAX    2816U /* one A / B buffer. 30 fps video + 36 kHz audio = 2768 B */
#define PL_SIDE_MAX      64U   /* largest side area the MCU accepts */

/* ---- Pi -> MCU command frames ---- */
#define PL_CMD_SOF0        0x45U /* 'E' */
#define PL_CMD_SOF1        0x52U /* 'R' */
#define PL_CMD_OVERHEAD    5U    /* SOF0 SOF1 type len ... crc8 */
#define PL_CMD_MAX_PAYLOAD 48U

#define PL_CMD_STREAM_START  0x10U /* PlStreamStart */
#define PL_CMD_STRIP_GLOBAL  0x20U /* PlStripGlobal */
#define PL_CMD_STRIP_SEGMENT 0x21U /* PlStripSegment */
#define PL_CMD_DEBUG         0x30U /* PlDebugConfig */

#define PL_STREAM_MAGIC 0x5354U /* "TS": first field of STREAM_START, guards against junk */

/* ---- Pi -> MCU stream packets ---- */
#define PL_PKT_HDR0       0xA5U
#define PL_PKT_HDR1       0x5AU
#define PL_PKT_HDR_SIZE   6U
#define PL_PKT_FLAG_FRAME 0x01U /* led[] holds a new frame: refresh the matrix */
#define PL_PKT_FLAG_END   0x02U /* last packet of the stream */

/* ---- MCU -> Pi messages ---- */
#define PL_MSG_SOF         0xA5U
#define PL_MSG_OVERHEAD    4U /* SOF type len ... crc8 */
#define PL_MSG_MAX_PAYLOAD 200U

#define PL_MSG_INFO   0x01U /* PlInfo */
#define PL_MSG_ACK    0x02U /* PlAck */
#define PL_MSG_STATUS 0x03U /* PlStatus */
#define PL_MSG_RESET  0x04U /* PlReset */
#define PL_MSG_EVENT    0x05U /* PlEvent */
#define PL_MSG_TASKS    0x06U /* PlTasksHeader + count * PlTaskEntry */
#define PL_MSG_LOG      0x07U /* PlLogHeader + text (not NUL terminated) */
#define PL_MSG_VAR_DESC 0x08U /* PlVarDesc + name (not NUL terminated) */
#define PL_MSG_VARS     0x09U /* PlVarsHeader + count * 4 byte values */

/* ---- stream state ---- */
#define PL_STATE_IDLE   0U
#define PL_STATE_BUFFER 1U
#define PL_STATE_PLAY   2U

/* ---- RESET reasons ---- */
#define PL_RESET_HEADER  1U /* bad packet header: lost sync */
#define PL_RESET_OVERRUN 2U /* the Pi sent more than the credit allowed */
#define PL_RESET_UART    3U /* UART overrun / framing / noise error */
#define PL_RESET_TIMEOUT 4U /* nothing received for 500 ms */
#define PL_RESET_CONFIG  5U /* STREAM_START rejected: a = packet size, b = led bytes */
#define PL_RESET_END     6U /* END packet played */
#define PL_RESET_POWER   7U /* input power failed */

/* ---- input power (PA4 = VIN / 11) ---- */
#define PL_POWER_OFF    0U /* no input voltage (running on USB / SWD) */
#define PL_POWER_ARMING 1U /* input present, waiting until it is stable */
#define PL_POWER_GOOD   2U
#define PL_POWER_FAIL   3U /* input dropped fast (relay opened), running on the capacitors */

/* ---- EVENT kinds ---- */
#define PL_EVENT_POWER 1U /* value = new PL_POWER_* state */

/* ---- reset cause flags (INFO.reset_flags, from RCC_CSR) ---- */
#define PL_RESETF_PIN  0x01U
#define PL_RESETF_POR  0x02U /* power on / brown out */
#define PL_RESETF_SOFT 0x04U
#define PL_RESETF_IWDG 0x08U
#define PL_RESETF_WWDG 0x10U
#define PL_RESETF_LPWR 0x20U

/* ---- LED strip effects ---- */
#define PL_STRIP_MAX_SEGMENTS 4U

#define PL_STRIP_OFF      0U
#define PL_STRIP_SOLID    1U /* c1 */
#define PL_STRIP_BREATHE  2U /* c2 <-> c1, param = minimum level */
#define PL_STRIP_RAINBOW  3U /* param = hue span over the segment, 32 = one full rainbow */
#define PL_STRIP_CHASE    4U /* comet c1 over c2, param = tail length */
#define PL_STRIP_BLINK    5U /* c1 / c2 */
#define PL_STRIP_GRADIENT 6U /* c1 -> c2, scrolls when speed > 0 */
#define PL_STRIP_THEATER  7U /* every param-th LED c1, others c2, marching */
#define PL_STRIP_TWINKLE  8U /* random sparkles c1 over c2, param = density */
#define PL_STRIP_SCANNER  9U /* bouncing dot c1 over c2, param = tail length */
#define PL_STRIP_MODES    10U

#define PL_SEGF_REVERSE 0x01U /* run the effect backwards */
#define PL_SEGF_MIRROR  0x02U /* render the first half, mirror it onto the second half */

/* speed: animation rate, speed / 64 cycles per second (64 = 1 Hz, 255 = ~4 Hz, 0 = frozen) */

/* ---- debug channel ---- */
#define PL_VAR_U8   0U
#define PL_VAR_I8   1U
#define PL_VAR_U16  2U
#define PL_VAR_I16  3U
#define PL_VAR_U32  4U
#define PL_VAR_I32  5U
#define PL_VAR_F32  6U
#define PL_VAR_BOOL 7U
/* VARS values are 4 bytes each: integers zero / sign extended to 32 bit, F32 as IEEE 754 single */

#define PL_DEBUG_SEND_DESC 0x01U /* PlDebugConfig.flags: send every VAR_DESC now */

#define PL_LOG_DEBUG 0U
#define PL_LOG_INFO  1U
#define PL_LOG_WARN  2U
#define PL_LOG_ERROR 3U

#define PL_VAR_NAME_MAX 24U
#define PL_LOG_TEXT_MAX 80U

/* ---- payloads ---- */
#pragma pack(push, 1)

typedef struct
{
    uint16_t magic; /* PL_STREAM_MAGIC */
    uint16_t packet_size;
    uint16_t led_bytes; /* 0 (audio only) or matrix_leds * 3 */
    uint16_t audio_samples;
    uint8_t side_max;
    uint8_t flags; /* reserved, 0 */
} PlStreamStart;

typedef struct
{
    uint8_t enabled;
    uint8_t brightness; /* global, 0..255 */
    uint8_t seg_count;  /* active segments 0..PL_STRIP_MAX_SEGMENTS */
    uint8_t reserved;
} PlStripGlobal;

typedef struct
{
    uint8_t index; /* 0..PL_STRIP_MAX_SEGMENTS - 1 */
    uint8_t mode;  /* PL_STRIP_* */
    uint16_t start;
    uint16_t count;
    uint8_t speed;
    uint8_t param;
    uint8_t brightness; /* per segment, 0..255 */
    uint8_t flags;      /* PL_SEGF_* */
    uint8_t c1[3];      /* r, g, b */
    uint8_t c2[3];
} PlStripSegment;

typedef struct
{
    uint8_t proto;
    uint8_t state; /* PL_STATE_* */
    uint16_t boot_id;
    uint32_t uptime_ms;
    uint8_t reset_flags; /* PL_RESETF_* */
    uint8_t power_state; /* PL_POWER_* */
    uint16_t vin_mv;
    uint16_t max_packet;
    uint8_t side_max;
    uint8_t pwm_top;
    uint32_t rate_mhz; /* audio sample rate in mHz */
    uint16_t matrix_leds;
    uint16_t strip_leds;
    uint16_t strip_crc; /* CRC-16/CCITT-FALSE over PlStripGlobal + the active PlStripSegment payloads */
    uint16_t rx_errors; /* UART errors, bad frames, stream resets */
    uint16_t audio_underruns;
    uint16_t led_underruns; /* WS2812 refills that came too late */
    uint16_t cmd_count;     /* valid command frames received */
    uint16_t cpu_permille;  /* 1000 - idle task share */
    uint8_t power_events;   /* times the input became GOOD */
    uint8_t vars_count;     /* registered watch variables */
    uint16_t vars_sig;      /* CRC-16 over the names / types: changed -> ask for VAR_DESC again */
    uint16_t logs_dropped;  /* log lines lost because the log ring was full */
} PlInfo;

typedef struct
{
    uint16_t packet_size;
    uint16_t led_bytes;
    uint16_t audio_samples;
    uint8_t side_max;
    uint8_t pwm_top;
    uint32_t rate_mhz;
} PlAck;

typedef struct
{
    uint16_t consumed;  /* packets fully played (wraps) */
    uint16_t underruns; /* audio underruns in this stream */
    uint8_t state;
    uint8_t matrix_skips; /* frames dropped because the matrix was still busy (wraps) */
} PlStatus;

typedef struct
{
    uint8_t reason; /* PL_RESET_* */
    uint16_t a;
    uint16_t b;
} PlReset;

typedef struct
{
    uint8_t kind;  /* PL_EVENT_* */
    uint8_t value; /* PL_EVENT_POWER: new PL_POWER_* */
    uint16_t vin_mv;
    uint32_t uptime_ms;
} PlEvent;

typedef struct
{
    uint8_t count;
    uint8_t reserved;
    uint16_t cpu_permille; /* whole CPU, 1000 - idle */
    uint32_t window_ms;    /* measurement window */
} PlTasksHeader;

typedef struct
{
    char name[12];             /* not NUL terminated when 12 long */
    uint16_t stack_free_words; /* minimum ever, 1 word = 4 bytes */
    uint16_t cpu_permille;     /* share of the window (interrupts count to the task they hit) */
} PlTaskEntry;

typedef struct
{
    uint16_t period_ms; /* VARS period, 0 = off, minimum 20 */
    uint8_t flags;      /* PL_DEBUG_* */
    uint8_t reserved;
} PlDebugConfig;

typedef struct
{
    uint8_t level; /* PL_LOG_* */
    uint8_t reserved;
    uint16_t seq; /* log line counter, gaps = lost lines */
    uint32_t uptime_ms;
} PlLogHeader;

typedef struct
{
    uint8_t index;
    uint8_t type;  /* PL_VAR_* */
    uint8_t count; /* number of registered variables */
    uint8_t reserved;
} PlVarDesc;

typedef struct
{
    uint8_t first; /* index of the first value */
    uint8_t count; /* values in this message */
    uint16_t reserved;
    uint32_t uptime_ms; /* sample time */
} PlVarsHeader;

#pragma pack(pop)

#define PL_TASKS_MAX ((PL_MSG_MAX_PAYLOAD - sizeof(PlTasksHeader)) / sizeof(PlTaskEntry))
#define PL_VARS_MAX  ((PL_MSG_MAX_PAYLOAD - sizeof(PlVarsHeader)) / 4U)

#ifdef __cplusplus
static_assert(sizeof(PlStreamStart) == 10U, "protocol layout");
static_assert(sizeof(PlStripGlobal) == 4U, "protocol layout");
static_assert(sizeof(PlStripSegment) == 16U, "protocol layout");
static_assert(sizeof(PlInfo) == 42U, "protocol layout");
static_assert(sizeof(PlDebugConfig) == 4U, "protocol layout");
static_assert(sizeof(PlLogHeader) == 8U, "protocol layout");
static_assert(sizeof(PlVarDesc) == 4U, "protocol layout");
static_assert(sizeof(PlVarsHeader) == 8U, "protocol layout");
static_assert(sizeof(PlLogHeader) + PL_LOG_TEXT_MAX <= PL_MSG_MAX_PAYLOAD, "protocol layout");
static_assert(sizeof(PlVarDesc) + PL_VAR_NAME_MAX <= PL_MSG_MAX_PAYLOAD, "protocol layout");
static_assert(sizeof(PlAck) == 12U, "protocol layout");
static_assert(sizeof(PlStatus) == 6U, "protocol layout");
static_assert(sizeof(PlReset) == 5U, "protocol layout");
static_assert(sizeof(PlEvent) == 8U, "protocol layout");
static_assert(sizeof(PlTasksHeader) == 8U, "protocol layout");
static_assert(sizeof(PlTaskEntry) == 16U, "protocol layout");
static_assert(PL_CMD_OVERHEAD + sizeof(PlStripSegment) <= 26U, "a segment frame must fit the default side area");
#endif

#endif /* PI_LINK_PROTOCOL_H */
