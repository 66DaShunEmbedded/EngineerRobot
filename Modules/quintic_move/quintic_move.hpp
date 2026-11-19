#pragma once

// #include "stdint.h"

namespace Control
{
class QuinticMove
{
   public:
    QuinticMove();
    void update();
    void plan(float target);

   private:
    float c0 = 0.0f, c1 = 0.0f, c2 = 0.0f, c3 = 0.0f, c4 = 0.0f, c5 = 0.0f;
    float T     = 0.6f;
    float cnt   = 0;
    float v_max = 4.0f;
    float a_max = 8.0f;
    float dt    = 0.005;
};
}  // namespace Control