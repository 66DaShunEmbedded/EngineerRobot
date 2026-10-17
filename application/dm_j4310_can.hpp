#pragma once

#include "dm_j4310.hpp"

namespace Modules
{

bool InitJ4310Can(uint16_t feedback_id);

bool SendJ4310Can(const DMCanFrame &frame);

}  // namespace Modules