#pragma once

#include "dm_j4310.hpp"

namespace Modules
{

struct DMJ4310Command
{
    float position_rad = 0.0f;
    float velocity_rad_s = 0.0f;

    float kp = 0.0f;
    float kd = 0.0f;

    float torque_nm = 0.0f;
};

enum class DMJ4310State
{
    Disabled,  
    Starting,  
    Running,   
    Tripped    
};

enum class DMJ4310StopReason
{
    None,
    FeedbackTimeout,
    MotorFault,
    SendFailed,
    InvalidCommand,
    UnexpectedDisabled,
    FeedbackQueueOverflow,
    CanBusError,
    CanRxOverflow
};

class DMJ4310Control
{
public:
    DMJ4310Control(DMJ4310 &motor,
                uint32_t startup_timeout_ms,
                uint8_t enabled_status_code = 0xFFU);

    bool start(const DMJ4310Command &command, uint32_t now_ms);

    bool setCommand(const DMJ4310Command &command);

    void stop();

    void update(uint32_t now_ms);

    void reportFault(DMJ4310StopReason reason)
    {
        if (reason != DMJ4310StopReason::None)
        {
            trip(reason);
        }
    }

    DMJ4310State getState() const;
    DMJ4310StopReason getStopReason() const;
    

private:
    bool isCommandValid(const DMJ4310Command &command) const;
    void trip(DMJ4310StopReason reason);

    DMJ4310 &motor_;
    DMJ4310Command command_{};

    DMJ4310State state_ = DMJ4310State::Disabled;
    DMJ4310StopReason stop_reason_ = DMJ4310StopReason::None;

    uint32_t startup_timeout_ms_;
    uint32_t start_ms_ = 0;

    uint8_t enabled_status_code_;
};

}  // namespace Modules