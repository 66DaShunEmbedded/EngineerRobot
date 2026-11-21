/**
 * @file app_tasks.hpp
 * @brief Handles of the tasks created by StartApplication(), for diagnostics (stack / CPU telemetry).
 */

#pragma once

#include <cstdint>

#include "FreeRTOS.h"
#include "task.h"

namespace MainTask
{

/** @param list receives the handle array. @return number of handles */
uint32_t appTasks(TaskHandle_t const **list);

}  // namespace MainTask
