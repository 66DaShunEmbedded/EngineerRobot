/*和TIM硬件沟通的一个接口
 */
#pragma once

#include <stm32f1xx_hal.h>  //固定位数整数类型

namespace Hardware
{

class Encoder
{
   public:
    virtual ~Encoder()          = default;
    virtual int32_t ReadDelta() = 0;  // 距离上次调用的计数增量，带正负
};

}  // namespace Hardware