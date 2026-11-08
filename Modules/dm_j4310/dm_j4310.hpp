#pragma once

#include "can_motor/can_motor.hpp"

namespace Hardware
{
class DMJ4310 : public Hardware::Motor
{
   public:
    enum class Mode : uint16_t
    {
        MIT              = 0x000,
        PositionVelocity = 0x100,
        Velocity         = 0x200
    };

    struct Limits
    {
        float position;
        float velocity;
        float torque;
    };

    struct Feedback
    {
        float position           = 0.0f;
        float velocity           = 0.0f;
        float torque             = 0.0f;
        uint8_t state            = 0;
        uint8_t mosTemperature   = 0;
        uint8_t rotorTemperature = 0;
    } dmFeedback;

    DMJ4310(Hardware::CAN &can, uint8_t motorId, uint16_t masterId, Limits limits, Mode mode)
        : Motor(can, motorId), masterId_(masterId), limits_(limits), mode_(mode)
    {
    }

    uint16_t feedbackCanId() const override { return masterId_; }
    bool receiveFrame(const CAN_RxHeaderTypeDef &header, const uint8_t data[8]) override;
    void update() override { updateConnectStatus(); }

    HAL_StatusTypeDef enable();
    HAL_StatusTypeDef disable();
    HAL_StatusTypeDef clearFault();
    HAL_StatusTypeDef setZeroPosition();
    HAL_StatusTypeDef sendMit(float position, float velocity, float kp, float kd, float torque);
    HAL_StatusTypeDef sendPositionVelocity(float position, float velocity);
    HAL_StatusTypeDef sendVelocity(float velocity);

   private:
    uint16_t masterId_;
    Limits limits_;
    Mode mode_;

    bool sharesFeedbackCanId() const override { return true; }
    HAL_StatusTypeDef sendSpecial(uint8_t command);
};
}  // namespace Hardware
