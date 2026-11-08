#include "timencoder.hpp"

namespace Hardware
{
TimEncoder::TimEncoder(const Config &init_config) { config = init_config; }

void TimEncoder::Init()
{
    HAL_TIM_Encoder_Start(config.tim, TIM_CHANNEL_ALL);
    last_count_ = static_cast<uint16_t>(__HAL_TIM_GET_COUNTER(config.tim));
}

int32_t TimEncoder::ReadDelta()
{
    const uint16_t count = static_cast<uint16_t>(__HAL_TIM_GET_COUNTER(config.tim));
    const int16_t delta  = static_cast<int16_t>(static_cast<uint16_t>(count - last_count_));
    last_count_          = count;

    return config.invert ? -delta : delta;
}
}  // namespace Hardware