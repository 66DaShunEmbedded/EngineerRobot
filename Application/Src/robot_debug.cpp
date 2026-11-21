/**
 * @file robot_debug.cpp
 * @brief Robot variables for the web page (Pi link debug channel, Modules/debug/debug.hpp).
 *
 * Raw values only, in the units the code uses (rad, rotor rpm, raw current): unit conversion and derived
 * status (clamp open / closing / closed, angles in degrees, ...) are computed on the Pi in
 * pi/erlink/robot.py -> GET /api/robot. Keep the names in sync with robot.py. Everything registered here
 * is also listed as is in GET /api/debug/vars.
 *
 * Sampled every 100 ms by default (the Pi can change it). Up to Debug::kMaxVars variables in total,
 * 32 bit max each, names <= 24 chars. Add more here, or call Debug::Watch() from the owning task.
 */

#include "debug/debug.hpp"
#include "device.hpp"
#include "pi_task.hpp"
#include "robot_arm.hpp"

namespace MainTask
{

// Defined in global_event.cpp
extern bool inited;
extern bool enabled;
extern RobotArmController arm;

void registerRobotDebug()
{
    using Debug::Watch;

    // Clamp = arm hand (M3508, force control: catching -> close with force 2.8, else open with -0.4)
    Watch("clamp.closing", &arm.catching);                          // command: true = catch, false = release
    Watch("clamp.online", devices.arm_hand.isConnectedPtr());      // CAN feedback within 200 ms
    Watch("clamp.pos_rad", &devices.arm_hand.acc_posit_);          // output shaft, accumulated since boot
    Watch("clamp.speed", &devices.arm_hand.feedback_.speed_);      // rotor rpm (19.2:1 gearbox)
    Watch("clamp.current", &devices.arm_hand.feedback_.current_);  // raw, +-16384 = +-20 A
    Watch("clamp.temp", &devices.arm_hand.feedback_.temperature_); // deg C

    // Arm pitch (DM-J4310, MIT mode)
    Watch("pitch.pos_rad", &devices.arm_pitch.dmFeedback.position);
    Watch("pitch.target_rad", &arm.pitch);
    Watch("pitch.online", devices.arm_pitch.isConnectedPtr());
    Watch("pitch.state", &devices.arm_pitch.dmFeedback.state);  // 0 disabled, 1 enabled, 8..14 fault
    Watch("pitch.torque", &devices.arm_pitch.dmFeedback.torque);  // N*m
    Watch("pitch.temp", &devices.arm_pitch.dmFeedback.mosTemperature);

    // Arm roll (GM6020): roll = pos_rad - bias_rad
    Watch("roll.pos_rad", &devices.arm_roll.acc_posit_);
    Watch("roll.target_rad", &arm.roll);
    Watch("roll.bias_rad", &arm.roll_bias);
    Watch("roll.online", devices.arm_roll.isConnectedPtr());
    Watch("roll.out", &devices.arm_roll.output);  // current command, raw

    Watch("arm.attitude", arm.attitudeIndexPtr());  // preset 0..4 (robot_arm.cpp)

    // Remote control (FlySky iBUS): state 0 init, 1 ok, 2 disconnected; channels 1000..2000
    static const char *const kChannels[] = {
        "rc.ch0", "rc.ch1", "rc.ch2", "rc.ch3", "rc.ch4", "rc.ch5", "rc.ch6", "rc.ch7", "rc.ch8", "rc.ch9",
    };
    Watch("rc.state", &devices.ibus.current_state);
    for (uint32_t i = 0U; i < sizeof(kChannels) / sizeof(kChannels[0]); i++)
        Watch(kChannels[i], &devices.ibus.channels[i]);
    Watch("robot.enabled", &enabled);
    Watch("robot.inited", &inited);

    // Chassis wheels (M3508): rotor rpm, raw current, deg C
    Watch("fl.speed", &devices.wheel_1.feedback_.speed_);
    Watch("fl.current", &devices.wheel_1.feedback_.current_);
    Watch("fl.temp", &devices.wheel_1.feedback_.temperature_);
    Watch("fr.speed", &devices.wheel_2.feedback_.speed_);
    Watch("fr.current", &devices.wheel_2.feedback_.current_);
    Watch("fr.temp", &devices.wheel_2.feedback_.temperature_);
    Watch("bl.speed", &devices.wheel_3.feedback_.speed_);
    Watch("bl.current", &devices.wheel_3.feedback_.current_);
    Watch("bl.temp", &devices.wheel_3.feedback_.temperature_);
    Watch("br.speed", &devices.wheel_4.feedback_.speed_);
    Watch("br.current", &devices.wheel_4.feedback_.current_);
    Watch("br.temp", &devices.wheel_4.feedback_.temperature_);
}

}  // namespace MainTask
