#include "Clock.hpp"

void Clock::resetTimer() {
  delta = HAL_GetTick() - timer;
  frequency = 1000.0 / delta;
  timer = HAL_GetTick();
};

uint32_t Clock::timeIt() { return HAL_GetTick() - timer; };

float Clock::getFrameRate() { return frequency; };