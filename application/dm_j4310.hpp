#pragma once

#include <cstdint>

namespace Modules
{

// 一帧 CAN 数据
struct DMCanFrame
{
    uint16_t id = 0;
    uint8_t length = 0;
    uint8_t data[8] = {};
};


using DMCanSendFunction = bool (*)(const DMCanFrame &frame);


struct DMJ4310Config
{
    uint16_t motor_id;
    uint16_t feedback_id;

    float position_max;   
    float velocity_max;  
    float torque_max;     

    uint32_t timeout_ms; 
};


struct DMJ4310Feedback
{
    float position_rad = 0.0f;
    float velocity_rad_s = 0.0f;
    float torque_nm = 0.0f;

    uint8_t mos_temperature = 0;
    uint8_t motor_temperature = 0;
    uint8_t status_code = 0;

    uint32_t last_rx_ms = 0;
    bool received = false;
};

class DMJ4310
{
public:
    DMJ4310(const DMJ4310Config &config,
            DMCanSendFunction send_function);

    bool enable();
    bool disable();
    
    bool sendMIT(float position_rad,
                 float velocity_rad_s,
                 float kp,
                 float kd,
                 float torque_nm);

    bool onReceive(const DMCanFrame &frame, uint32_t now_ms);

    bool isOnline(uint32_t now_ms) const;

    bool hasFault() const;

    DMJ4310Feedback getFeedback() const;

    DMJ4310Config getConfig() const
    {
        return config_;
    }

private:
    bool sendSpecialCommand(uint8_t command);

    DMJ4310Config config_;
    DMCanSendFunction send_function_;
    DMJ4310Feedback feedback_;
};

}  // namespace Modules