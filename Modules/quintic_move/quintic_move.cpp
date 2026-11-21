#include "quintic_move.hpp"

namespace Control
{
void QuinticMove::plan(float target)
{
    cnt = 0;
    c0  = target;
    c1  = v_max;
    c2  = a_max / 2.0f;
    c3  = 0.0f;
}
}  // namespace Control