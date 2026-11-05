#include "clock.hpp"

#include "FreeRTOS.h"
#include "task.h"


void Modules::Clock::resetTimer()
{
    delta     = xTaskGetTickCount() - timer;
    frequency = 1000.0 / delta;
    timer     = xTaskGetTickCount();
};

uint32_t Modules::Clock::timeIt() { return xTaskGetTickCount() - timer; };

float Modules::Clock::getFrameRate() { return frequency; };