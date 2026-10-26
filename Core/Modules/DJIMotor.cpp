#include "DJIMotor.hpp"

#include <math.h>

namespace Modules
{

bool CAN::addMotor(Motor &motor)
{
    const uint16_t id = motor.feedbackCanId;
    for (uint8_t i = 0; i < motorCount_; ++i)
    {
        if (motors_[i]->feedbackCanId == id)
            return false;
    }

    motors_[motorCount_++] = &motor;
    return true;
}

void CAN::init()
{
    CAN_FilterTypeDef filter    = {};
    filter.FilterIdHigh         = 0x200 << 5;
    filter.FilterIdLow          = 0;
    filter.FilterMaskIdHigh     = 0x7F0 << 5;
    filter.FilterMaskIdLow      = 0;
    filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
    filter.FilterBank           = 0;
    filter.FilterMode           = CAN_FILTERMODE_IDMASK;
    filter.FilterScale          = CAN_FILTERSCALE_32BIT;
    filter.FilterActivation     = CAN_FILTER_ENABLE;
    filter.SlaveStartFilterBank = 14;

    while (HAL_CAN_ConfigFilter(handle_, &filter) != HAL_OK)
        ;
    while (HAL_CAN_ActivateNotification(handle_, CAN_IT_RX_FIFO0_MSG_PENDING) != HAL_OK)
        ;
    while (HAL_CAN_Start(handle_) != HAL_OK)
        ;
}

void CAN::handleRxInterrupt(CAN_HandleTypeDef *handle)
{
    CAN_RxHeaderTypeDef header = {};
    uint8_t data[8]            = {};
    HAL_CAN_GetRxMessage(handle_, CAN_RX_FIFO0, &header, data);

    for (uint8_t i = 0; i < motorCount_; ++i)
    {
        if (motors_[i]->receiveFrame(header, data))
        {
            break;
        }
    }
}

HAL_StatusTypeDef CAN::sendMotorCommand(uint32_t frameId, uint8_t motorId, int16_t output)
{
    TxFrame *frame = nullptr;
    for (uint8_t i = 0; i < txFrameCount_; ++i)
    {
        if (txFrames_[i].id == frameId)
        {
            frame = &txFrames_[i];
            break;
        }
    }

    if (frame == nullptr)
    {
        if (txFrameCount_ >= MaxTxFrames)
            return HAL_ERROR;
        frame     = &txFrames_[txFrameCount_++];
        frame->id = frameId;
    }

    const uint8_t slot      = static_cast<uint8_t>((motorId - 1) % 4);
    const uint8_t offset    = static_cast<uint8_t>(slot * 2);
    frame->data[offset]     = static_cast<uint8_t>(output >> 8);
    frame->data[offset + 1] = static_cast<uint8_t>(output);

    CAN_TxHeaderTypeDef header = {};
    header.StdId               = frameId;
    header.IDE                 = CAN_ID_STD;
    header.RTR                 = CAN_RTR_DATA;
    header.DLC                 = 8;
    header.TransmitGlobalTime  = DISABLE;

    uint32_t mailbox = 0;
    return HAL_CAN_AddTxMessage(handle_, &header, frame->data, &mailbox);
}

bool Motor::receiveFrame(const CAN_RxHeaderTypeDef &header, const uint8_t data[8])
{
    if (header.StdId != feedbackCanId)
        return false;

    feedback_.id_          = header.StdId;
    feedback_.angle_       = (data[0] << 8) | data[1];
    feedback_.speed_       = (data[2] << 8) | data[3];
    feedback_.current_     = (data[4] << 8) | data[5];
    feedback_.temperature_ = data[6];

    clock_.resetTimer();
    return true;
}

bool Motor::updateConnectStatus()
{
    isConnected_ = clock_.timeIt() < 200;
    return isConnected_;
}

HAL_StatusTypeDef M3508::send(int16_t output)
{
    const uint32_t frameId = motorId_ <= 4 ? 0x200 : 0x1FF;
    return can_.sendMotorCommand(frameId, motorId_, output);
}

void M3508::update()
{
    if (!isConnected_)
        return;
    static int16_t count      = 0;
    static int16_t last_angle = feedback_.angle_;
    if ((int16_t)feedback_.angle_ - last_angle > 7000)
    {
        count--;
    }
    else if ((int16_t)feedback_.angle_ - last_angle < -7000)
    {
        count++;
    }
    last_angle = (int16_t)feedback_.angle_;

    acc_posit_ = isConnected_
                     ? ((int16_t)feedback_.angle_ + 8192.0f * count) / (8192.0f * REDUCTION_RATIO) * 2 * (float)M_PI
                     : 0;

    float temp_posit = acc_posit_;
    while (temp_posit > (float)M_PI)
    {
        temp_posit -= 2 * (float)M_PI;
    }
    while (temp_posit < -(float)M_PI)
    {
        temp_posit += 2 * (float)M_PI;
    }
    posit_ = temp_posit;
}

void M3508::toAngle(float angle)
{
    if (!isConnected_)
        return;

    float target      = angle;
    float current     = posit_;
    float error       = target - current;
    float targetSpeed = pidPos_.calculate(error);
    pidVel_.setTarget(targetSpeed);
    float output = pidVel_.calculate(feedback_.speed_);
    send(static_cast<int16_t>(output));
}

HAL_StatusTypeDef GM6020::sendVoltage(int16_t output)
{
    const uint32_t frameId = motorId_ <= 4 ? 0x1FF : 0x2FF;
    return can_.sendMotorCommand(frameId, motorId_, output);
}

HAL_StatusTypeDef GM6020::sendCurrent(int16_t output)
{
    const uint32_t frameId = motorId_ <= 4 ? 0x1FE : 0x2FE;
    return can_.sendMotorCommand(frameId, motorId_, output);
}

void GM6020::update()
{
    updateConnectStatus();

    static int16_t count      = 0;
    static int16_t last_angle = feedback_.angle_;
    if ((int16_t)feedback_.angle_ - last_angle > 7000)
    {
        count--;
    }
    else if ((int16_t)feedback_.angle_ - last_angle < -7000)
    {
        count++;
    }
    last_angle = (int16_t)feedback_.angle_;

    acc_posit_ = isConnected_ ? ((int16_t)feedback_.angle_ + 8192.0f * count) / 8192.0f * 2 * (float)M_PI : 0;

    float temp_posit = acc_posit_;
    while (temp_posit > (float)M_PI)
    {
        temp_posit -= 2 * (float)M_PI;
    }
    while (temp_posit < -(float)M_PI)
    {
        temp_posit += 2 * (float)M_PI;
    }
    posit_ = temp_posit;
}

}  // namespace Modules
