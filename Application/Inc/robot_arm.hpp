#pragma once

#include "device.hpp"

class RobotArmController
{
   public:
    explicit RobotArmController(Hardware::M3508 &arm_hand,
                                Hardware::GM6020 &arm_roll,
                                Hardware::DMJ4310 &arm_pitch,
                                Hardware::CAN *can_)
        : arm_hand(arm_hand), arm_roll(arm_roll), arm_pitch(arm_pitch), roll(0), pitch(0), catching(false)
    {
    }
    void update();
    void setRoll(float r) { roll = r; }
    void setPitch(float p) { pitch = p; }
    void catches() { catching = true; }
    void releases() { catching = false; }

    bool setAttitudes(uint8_t index);

    bool handResetZero();
    float roll_bias = 1.98f;

   private:
    Hardware::CAN *canbus;
    float hand_max_pos  = 0.0f;
    float hand_min_pos  = 0.0f;
    bool hand_upbound   = false;
    bool hand_downbound = false;

    Hardware::M3508 &arm_hand;
    Hardware::GM6020 &arm_roll;
    Hardware::DMJ4310 &arm_pitch;

    float roll;
    float pitch;
    bool catching;

    uint8_t current_attitude_index = 0;
};