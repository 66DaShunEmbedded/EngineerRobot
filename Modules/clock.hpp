#include "stm32f1xx_hal.h"

#ifndef MODULES_CLOCK_HPP
#define MODULES_CLOCK_HPP
namespace Modules
{
class Clock
{
   private:
    uint32_t timer  = HAL_GetTick();
    uint32_t delta  = 0;
    float frequency = 0;

   public:
    void resetTimer();
    uint32_t timeIt();
    float getFrameRate();
};
}  // namespace Modules

#endif  // MODULES_CLOCK_HPP