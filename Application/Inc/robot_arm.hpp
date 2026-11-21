#pragma once

#include "device.hpp"

constexpr float attitudes[7][2] = {
    {-0.75f, 0.0f}, {-2.0f, 0.0f}, {-0.37f, -1.48f}, {2.4f, -3.11f}, {2.2f, -3.14f}, {0.0f, 0.0f}, {-0.75f, 0.0f}};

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
    void catches() { catch_ = true; }
    void releases() { catch_ = false; }

    bool setAttitudes(uint8_t index);
    /** Preset attitude selected last (0..4), for Debug::Watch (Pi telemetry) */
    const uint8_t *attitudeIndexPtr() const { return &current_attitude_index; }

    bool handResetZero();
    float roll_bias = 2.03f;

    float roll;
    float pitch     = 0.8f;
    float lastPitch = 0.8f;
    float dm_kp     = 9.5f;
    float dm_kd     = 0.7f;

    bool catching           = false;
    bool catch_             = false;
    bool exchange           = false;
    bool picking_golden_ore = false;

   private:
    bool enabled = false;
    Hardware::CAN *canbus;
    uint32_t cnt_movement = 0;
    float hand_max_pos    = 0.0f;
    float hand_min_pos    = 0.0f;
    bool hand_upbound     = false;
    bool hand_downbound   = false;
    uint32_t threshold    = 0;

    Hardware::M3508 &arm_hand;
    Hardware::GM6020 &arm_roll;
    Hardware::DMJ4310 &arm_pitch;

    uint8_t current_attitude_index = 0;
};