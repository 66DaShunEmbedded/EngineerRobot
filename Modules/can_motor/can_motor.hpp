#pragma once
#include "can.h"
#include "clock/clock.hpp"

#ifndef MODULES_CAN_MOTOR_HPP
#define MODULES_CAN_MOTOR_HPP
namespace Hardware
{
class Motor;
class CAN;

class CAN
{
   private:
    static constexpr uint8_t MaxMotors   = 10;
    static constexpr uint8_t MaxTxFrames = 25;

    struct TxFrame
    {
        uint32_t id;
        uint8_t data[8];  // 【修复Bug 1】必须存储8字节实体数据，绝不能存指针！
        uint8_t length;
    };

    CAN_HandleTypeDef *handle_;
    Motor *motors_[MaxMotors] = {};
    uint8_t motorCount_       = 0;

    // 【修复Bug 2 & 3】标准环形队列成员变量
    TxFrame txFrames_[MaxTxFrames]         = {};
    volatile uint8_t txHead_               = 0;
    volatile uint8_t txTail_               = 0;
    volatile uint8_t txFrameCount_         = 0;
    volatile uint32_t lastReceivedId_      = 0;
    volatile uint32_t unmatchedFrameCount_ = 0;

   public:
    CAN(CAN_HandleTypeDef *handle) : handle_(handle) {}

    HAL_StatusTypeDef addTxFrame(uint32_t id, const uint8_t *data, uint8_t length);
    bool addMotor(Motor &motor);
    void init();
    void handleRxInterrupt(CAN_HandleTypeDef *handle);
    HAL_StatusTypeDef sendMotorCommand(uint32_t frameId, uint8_t motorId, int16_t output);
    void update();
};

class Motor
{
    friend class CAN;

   protected:
    CAN &can_;
    uint8_t motorId_;
    Hardware::Clock clock_;
    bool isConnected_                      = false;
    bool receivedFeedback_                 = false;
    virtual uint16_t feedbackCanId() const = 0;
    virtual bool validConfiguration() const { return true; }
    virtual bool sharesFeedbackCanId() const { return false; }
    void markFrameReceived();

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

    virtual bool receiveFrame(const CAN_RxHeaderTypeDef &header, const uint8_t data[8]);
    void updateConnectStatus();
    bool isConnected() const { return isConnected_; }
    /** The connection flag itself, for Debug::Watch (Pi telemetry) */
    const bool *isConnectedPtr() const { return &isConnected_; }
    virtual void update() = 0;
};

}  // namespace Hardware

#endif  // MODULES_CAN_MOTOR_HPP