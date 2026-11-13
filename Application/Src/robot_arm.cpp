#include "robot_arm.hpp"

#include "m3508/m3508.hpp"
#include "math.h"

const float attitudes[5][4] = {{-0.70f, 0.0f, 3.0f, 0.7f},
                               {-2.0f, 0.0f, 3.0f, 0.7f},
                               {-0.37f, -1.57f, 3.0f, 0.7f},
                               {2.4f, -3.14f, 0.8f, 1.2f},
                               {1.4f, -3.14f, 7.0f, 2.0f}};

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
        if (catching)
        {
            arm_hand.setForce(2.8);
        }
        else
        {
            arm_hand.setForce(-0.4);
        }
        arm_hand.send();

        cnt++;
        if (catching)
            arm_roll.pidPos.updatePidConfig(2300, 0, 120);
        else
            arm_roll.pidPos.updatePidConfig(500, 0, 50);
        if (cnt < threshold)
        {
            arm_pitch.sendMit(pitch / 2.0f, 0.3f, dm_kp, dm_kd, 2.0f);
            arm_roll.sendCurrent();
        }
        else
        {
            if (catching)
            {
                float force = -(0.503 * 0.10 - 0.365 * 0.05) * 9.8 * sinf(arm_roll.acc_posit_ - roll_bias) *
                              sinf(arm_pitch.dmFeedback.position - 1.2) / 1.2 * 16384;
                arm_roll.setTf(force);
            }
            else
            {
                arm_roll.setTf(0.0);
            }
            arm_roll.setTargetPos(roll + roll_bias);
            arm_roll.sendCurrent();

            if (cnt >= threshold * 3)
            {
                arm_pitch.sendMit(pitch, 0.3f, dm_kp, dm_kd, 2.0f);
            }
        }
    }
}

bool RobotArmController::setAttitudes(uint8_t index)
{
    if (index < 5)
    {
        if (current_attitude_index == index)
            return false;
        pitch = attitudes[index][0];
        cnt   = 0;

        if (roll != attitudes[index][1])
        {
            roll      = attitudes[index][1];
            threshold = 50;
        }
        else
        {
            threshold = 0;
        }
        // dm_kp                  = attitudes[index][2];
        // dm_kd                  = attitudes[index][3];
        current_attitude_index = index;
        return true;
    }
    return false;
}