#pragma once
#include "can_motor/can_motor.hpp"
#include "dm_j4310/dm_j4310.hpp"
#include "gm6020/gm6020.hpp"
#include "ibus/ibus.hpp"
#include "m3508/m3508.hpp"

typedef struct
{
    Hardware::CAN &canbus;

    Hardware::M3508 &wheel_1;
    Hardware::M3508 &wheel_2;
    Hardware::M3508 &wheel_3;
    Hardware::M3508 &wheel_4;

    Hardware::M3508 &arm_hand;
    Hardware::GM6020 &arm_roll;
    Hardware::DMJ4310 &arm_pitch;

    Hardware::IBUSDecoder &ibus;
} Device;

extern Device devices;