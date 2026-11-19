#include "can_motor/can_motor.hpp"
#include "m3508/m3508.hpp"
#include "mecanum_chassis/mecanum_chassis.hpp"

namespace Control
{

constexpr float max_accel = 1.0f;
constexpr float max_jerk  = 10.0f;

class ChassisController
{
   private:
    Hardware::M3508 *wheels_[4];
    float curr_vx = 0.0f;
    float curr_vy = 0.0f;
    float curr_ax = 0.0f;
    float curr_ay = 0.0f;

   public:
    Control::Mecanum_Config_t config_;
    Hardware::CAN *can_;
    void Update();

    ChassisController(const Control::Mecanum_Config_t &config, Hardware::CAN *can) : config_(config), can_(can) {}

    void setWheelMotors(Hardware::M3508 *fl, Hardware::M3508 *fr, Hardware::M3508 *bl, Hardware::M3508 *br)
    {
        wheels_[0] = fl;
        wheels_[1] = fr;
        wheels_[2] = bl;
        wheels_[3] = br;
    };

    void setTargetVelocity(float vx, float vy, float wz = 0.0f);

    void ramp2d(float vx, float vy);
};

}  // namespace Control

extern "C" void ERControllTask(void *parameter);
