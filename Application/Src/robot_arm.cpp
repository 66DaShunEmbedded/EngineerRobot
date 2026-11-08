#include "robot_arm.hpp"

#include "m3508/m3508.hpp"
#include "math.h"

constexpr float kp = 7.0f;
constexpr float kd = 0.7f;

float attitudes[3][3] = {{-0.70f, 0.0f, 0.0f}, {-1.8f, 0.0f, 0.0f}, {-0.3f, -1.57f, 0.0f}};

bool RobotArmController::handResetZero()
{
    static float previous_position = arm_hand.acc_posit_;
    static uint16_t still_count    = 0;

    if (!hand_upbound)
    {
        arm_hand.setForce(0.7);

        const float current_position = arm_hand.acc_posit_;
        if (fabsf(current_position - previous_position) < 0.01f)
        {
            if (++still_count >= 100)
            {
                arm_hand.setForce(0.0);
                hand_upbound = true;
                hand_max_pos = current_position;
                still_count  = 0;
            }
        }
        else
        {
            still_count       = 0;
            previous_position = current_position;
        }
    }
    else if (!hand_downbound)
    {
        arm_hand.setForce(-0.7);

        const float current_position = arm_hand.acc_posit_;
        if (fabsf(current_position - previous_position) < 0.01f)
        {
            if (++still_count >= 100)
            {
                arm_hand.setForce(0.0);
                hand_downbound = true;
                hand_min_pos   = current_position;
                still_count    = 0;
            }
        }
        else
        {
            still_count       = 0;
            previous_position = current_position;
        }
    }
    else
    {
        arm_hand.send();
        return true;
    }

    arm_hand.send();
    return false;
}

void RobotArmController::update()
{
    arm_hand.update();
    arm_roll.update();
    arm_pitch.update();

    if (1)
    {
        static float previous_position = arm_hand.acc_posit_;
        static uint16_t still_count    = 0;
        if (catching)
        {
            arm_hand.setForce(2.8);

            // const float current_position = arm_hand.acc_posit_;
            // if (fabsf(current_position - previous_position) < 0.6f)
            // {
            //     if (++still_count >= 50)
            //     {
            //         arm_hand.setForce(0.2);
            //         hand_max_pos = current_position;
            //     }
            // }
            // else
            // {
            //     still_count       = 0;
            //     previous_position = current_position;
            // }
        }
        else
        {
            arm_hand.setForce(-0.4);
            still_count = 0;
        }
        arm_hand.send();

        arm_roll.setTargetPos(roll + roll_bias);
        arm_roll.sendCurrent();

        arm_pitch.sendMit(pitch, 0.3f, kp, kd, 2.0f);
    }
}

bool RobotArmController::setAttitudes(uint8_t index)
{
    if (index < 3)
    {
        if (current_attitude_index == index)
            return false;
        pitch                  = attitudes[index][0];
        roll                   = attitudes[index][1];
        current_attitude_index = index;
        return true;
    }
    return false;
}