#include "clock.hpp"

void Hardware::Clock::resetTimer()
{
    const uint32_t now = HAL_GetTick();
    delta              = now - timer;
    if (delta > 0)
        frequency = 1000.0f / delta;
    timer = now;
};

uint32_t Hardware::Clock::timeIt() { return HAL_GetTick() - timer; };

float Hardware::Clock::getFrameRate() { return frequency; };