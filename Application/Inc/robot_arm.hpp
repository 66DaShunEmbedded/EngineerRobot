#pragma once

#include "device.hpp"

class RobotArmController
{
   public:
    explicit RobotArmController(Hardware::M3508 &arm_hand,
                                Hardware::GM6020 &arm_roll,
                                Hardware::DMJ4310 &arm_pitch,
                                Hardware::CAN *can_)
        : catching(false), canbus(can_), arm_hand(arm_hand), arm_roll(arm_roll), arm_pitch(arm_pitch)
    {
    }
    void update();
    void setRoll(float r) { roll = r; }
    void setPitch(float p) { pitch = p; }
    void catches() { catching = true; }
    void releases() { catching = false; }

    bool setAttitudes(uint8_t index);
    /** Preset attitude selected last (0..4), for Debug::Watch (Pi telemetry) */
    const uint8_t *attitudeIndexPtr() const { return &current_attitude_index; }

    bool handResetZero();
    float roll_bias = 2.03f;

    float roll;
    float pitch = 0.5f;
    float dm_kp = 5.0f;
    float dm_kd = 0.7f;
    bool catching;

   private:
    bool enabled = false;
    Hardware::CAN *canbus;
    uint32_t cnt        = 0;
    float hand_max_pos  = 0.0f;
    float hand_min_pos  = 0.0f;
    bool hand_upbound   = false;
    bool hand_downbound = false;
    uint32_t threshold  = false;

    Hardware::M3508 &arm_hand;
    Hardware::GM6020 &arm_roll;
    Hardware::DMJ4310 &arm_pitch;

    uint8_t current_attitude_index = 0;
};