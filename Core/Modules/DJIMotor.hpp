#pragma once

#include "Clock.hpp"
#include "PID.hpp"

#define REDUCTION_RATIO (3591.0f / 187.0f)

namespace Modules
{

class Motor;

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
    Clock clock_;
    bool isConnected_ = false;

   public:
    uint16_t feedbackCanId = 0;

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
};

class M3508 : public Motor
{
   private:
    HAL_StatusTypeDef send(int16_t output);
    void update();
    PID pidPos_;
    PID pidVel_;

   public:
    float rpm_       = 0.0f;
    float acc_posit_ = 0.0f;
    float posit_     = 0.0f;

    M3508(CAN &can, uint8_t motorId)
        : Motor(can, motorId), pidPos_(0.0, 1.0, 0.0, 0.0, 1), pidVel_(0.0, 1.0, 0.0, 0.0, 1)
    {
        feedbackCanId = motorId_ <= 4 ? 0x200 : 0x1FF;
    }

    void toAngle(float angle);
};

class GM6020 : public Motor
{
   private:
    // uint16_t feedbackCanId() const override;

   public:
    float angleDeg    = 0.0f;
    float angleDegAcc = 0.0f;
    float acc_posit_  = 0.0f;
    float posit_      = 0.0f;

    GM6020(CAN &can, uint8_t motorId) : Motor(can, motorId) { feedbackCanId = 0x204 + motorId_; }

    HAL_StatusTypeDef sendVoltage(int16_t output);
    HAL_StatusTypeDef sendCurrent(int16_t output);
    void update();
};

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan);

}  // namespace Modules
