#pragma once
#include "can.h"
#include "clock.hpp"

#ifndef MODULES_CAN_MOTOR_HPP
#define MODULES_CAN_MOTOR_HPP
namespace CanMotor
{
class Motor;
class CAN;

class CAN
{
   private:
    static constexpr uint8_t MaxMotors   = 8;
    static constexpr uint8_t MaxTxFrames = 5;

    struct TxFrame
    {
        uint32_t id;
        uint8_t data[8];
    };

    CAN_HandleTypeDef *handle_;
    Motor *motors_[MaxMotors]              = {};
    uint8_t motorCount_                    = 0;
    TxFrame txFrames_[MaxTxFrames]         = {};
    uint8_t txFrameCount_                  = 0;
    volatile uint32_t lastReceivedId_      = 0;
    volatile uint32_t unmatchedFrameCount_ = 0;

   public:
    CAN(CAN_HandleTypeDef *handle) : handle_(handle) {}

    bool addMotor(Motor &motor);
    void init();
    void handleRxInterrupt(CAN_HandleTypeDef *handle);
    HAL_StatusTypeDef sendMotorCommand(uint32_t frameId, uint8_t motorId, int16_t output);
};

class Motor
{
    friend class CAN;

   protected:
    CAN &can_;
    uint8_t motorId_;
    Modules::Clock clock_;
    bool isConnected_                      = false;
    virtual uint16_t feedbackCanId() const = 0;

   public:
    struct Feedback
    {
        uint16_t id_         = 0;
        uint16_t angle_      = 0;
        int16_t speed_       = 0;
        int16_t current_     = 0;
        uint8_t temperature_ = 0;
    } feedback_;

    Motor(CAN &can, uint8_t motorId) : can_(can), motorId_(motorId) {}
    virtual ~Motor() = default;

    bool receiveFrame(const CAN_RxHeaderTypeDef &header, const uint8_t data[8]);
    bool updateConnectStatus();
    virtual void update() = 0;
};

}  // namespace CanMotor

#endif  // MODULES_CAN_MOTOR_HPP