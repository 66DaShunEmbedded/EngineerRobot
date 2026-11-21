#include "robot_arm.hpp"

#include "m3508/m3508.hpp"
#include "math.h"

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

    if (arm_pitch.isConnected() && arm_roll.isConnected() && arm_hand.isConnected())
    {
        static uint16_t cnt_catch = 0;
        if (catch_)
        {
            if (catching)
                arm_hand.setForce(2.7);
            else
                arm_hand.setForce(0.7);

            if (cnt_catch > 50)
                catching = true;
            else
                cnt_catch++;
        }
        else
        {
            arm_hand.setForce(-0.4);
            catching  = false;
            cnt_catch = 0;
        }
        arm_hand.send();

        cnt_movement++;
        if (catching)
            arm_roll.pidPos.updatePidConfig(1200, 0, 100);
        else
            arm_roll.pidPos.updatePidConfig(1200, 20, 100);

        static float smooth_pitch = 0.0f;
        if (cnt_movement < threshold)
        {
            float target_pitch = (pitch + lastPitch) * 0.5f;
            float err          = target_pitch - smooth_pitch;
            smooth_pitch += Control::clamp(err, 0.05f);
            arm_pitch.sendMit(smooth_pitch, 0.3f, dm_kp, dm_kd, 1.0f);
            arm_roll.sendCurrent();
        }
        else
        {
            if (catching)
            {
                float force =
                    (-0.3885 * sinf(arm_roll.acc_posit_ - roll_bias) * sinf(arm_pitch.dmFeedback.position - 1.2) +
                     0.1201 * sinf(arm_pitch.dmFeedback.position - 1.2) * cosf(arm_roll.acc_posit_ - roll_bias)) /
                    0.741 / 1.6 * 16384;
                arm_roll.setTf(force);
            }
            else
            {
                arm_roll.setTf(0.0);
            }
            float target_roll        = (roll + roll_bias);
            static float smooth_roll = 0.0f;
            float err                = target_roll - smooth_roll;
            smooth_roll += Control::clamp(err, 0.1f);
            arm_roll.setTargetPos(smooth_roll);
            arm_roll.sendCurrent();

            if (fabsf(arm_roll.acc_posit_ - roll - roll_bias) < 0.1f && arm_roll.feedback_.speed_ < 0.09f)
            {
                float err = pitch - smooth_pitch;
                smooth_pitch += Control::clamp(err, 0.08f);
                arm_pitch.sendMit(smooth_pitch, 0.3, dm_kp, dm_kd, 1.0);
            }
        }
    }
}

bool RobotArmController::setAttitudes(uint8_t index)
{
    if (index < 7)
    {
        if (current_attitude_index == index)
            return false;

        if (index != 6)
            picking_golden_ore = false;

        lastPitch    = arm_pitch.dmFeedback.position;
        pitch        = attitudes[index][0];
        cnt_movement = 0;

        if (fabsf(arm_roll.acc_posit_ - roll_bias - attitudes[index][1]) > 0.1f)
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