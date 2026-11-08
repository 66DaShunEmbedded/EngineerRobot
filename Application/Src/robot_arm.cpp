#include "robot_arm.hpp"

#include "m3508/m3508.hpp"
#include "math.h"

constexpr float kp = 7.0f;
constexpr float kd = 0.7f;

float attitudes[3][3] = {{-0.70f, 0.0f, 0.0f}, {-1.7f, 0.0f, 0.0f}, {0.0f, -1.57f, 0.0f}};

bool RobotArmController::handResetZero()
{
    static float previous_position = arm_hand.feedback_.angle_;
    static uint16_t still_count    = 0;

    if (!hand_upbound)
    {
        arm_hand.setForce(0.5);

        const float current_position = arm_hand.feedback_.angle_;
        if (current_position == previous_position)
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
        arm_hand.setForce(-0.5);

        const float current_position = arm_hand.feedback_.angle_;
        if (current_position == previous_position)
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
        return true;
    return false;
}

void RobotArmController::update()
{
    arm_hand.update();
    arm_roll.update();
    arm_pitch.update();

    uint8_t data[8] = {0};
    if (catching)
    {
        arm_hand.setForce(0.5);
    }
    else
    {
        arm_hand.setForce(-0.5);
    }
    data[0] = (uint8_t)(arm_hand.output >> 8);
    data[1] = (uint8_t)(arm_hand.output & 0xFF);
    data[2] = (uint8_t)(arm_roll.output >> 8);
    data[3] = (uint8_t)(arm_roll.output & 0xFF);
    data[4] = 0x00;
    data[5] = 0x00;
    data[6] = 0x00;
    data[7] = 0x00;
    arm_roll.setTargetPos(roll + roll_bias);
    canbus->addTxFrame(0x1FE, data, 8);
    arm_pitch.sendMit(pitch, 0.3f, kp, kd, 2.0f);
}

bool RobotArmController::setAttitudes(uint8_t index)
{
    if (index < 3)
    {
        if (current_attitude_index == index)
            return false;
        pitch = attitudes[index][0];
        roll  = attitudes[index][1];
        // position  = attitudes[index][2];
        current_attitude_index = index;
        return true;
    }
    return false;
}