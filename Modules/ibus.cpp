#include "ibus.hpp"

#define IBUS_SERVO_FRAME_LEN 32U
#define IBUS_DMA_BUF_LEN     128U
#define IBUS_LINK_TIMEOUT_MS 100U

static uint8_t servo_dma_buf[IBUS_DMA_BUF_LEN];

namespace Modules
{
enum STATE IBUSDecoder::updateConnectStatus()
{
    current_state = (clock.timeIt() < 200 && channels[0] != 931) ? OK : DISCONNECTED;

    return current_state;
}

void IBUSDecoder::update()
{
    if (updateConnectStatus() == DISCONNECTED)
        restartDMA();
}

void IBUSDecoder::DecodeDMA(uint16_t rx_size)
{
    if (rx_size >= IBUS_SERVO_FRAME_LEN)
    {
        uint16_t max_offset = rx_size - IBUS_SERVO_FRAME_LEN;
        for (uint16_t offset = 0; offset <= max_offset; offset++)
        {
            const IbusFrame *frame = reinterpret_cast<const IbusFrame *>(&servo_dma_buf[offset]);

            if (frame->header_len == 0x20U && frame->header_cmd == 0x40U)
            {
                uint16_t sum = 0xFFFFU;
                for (uint8_t i = 0; i < 30U; i++)
                    sum -= servo_dma_buf[offset + i];

                if (sum == frame->checksum)
                {
                    for (uint8_t i = 0; i < IBUS_CHANNELS; i++)
                    {
                        channels[i] = frame->ch[i] & 0x0FFFU;
                    }

                    break;
                }
            }
        }

        clock.resetTimer();
    }
    restartDMA();
}
void IBUSDecoder::Init() { restartDMA(); }

void IBUSDecoder::restartDMA()
{
    HAL_UARTEx_ReceiveToIdle_DMA(servo, servo_dma_buf, IBUS_DMA_BUF_LEN);
    __HAL_DMA_DISABLE_IT(servo->hdmarx, DMA_IT_HT);
}

}  // namespace Modules