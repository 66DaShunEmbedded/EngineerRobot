#pragma once

#include <stm32f1xx_hal.h>

#include "encoder.hpp"

namespace Hardware
{
class TimEncoder : public Encoder
{
   private:
    uint16_t last_count_ = 0;

   public:
    struct Config
    {
        TIM_HandleTypeDef *tim;  // 哪个定时器
        bool invert;             // 编码器计数方向 和轮子转向的问题
        // 编码器情况下不需要pass channel
    } config;
    explicit TimEncoder(const Config &init_config);
    void Init();
    virtual int32_t ReadDelta() override;
};
}  // namespace Hardware