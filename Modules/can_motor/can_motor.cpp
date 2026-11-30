
#include "can_motor.hpp"

#include <string.h>  // 用于 memcpy

#include "FreeRTOS.h"
#include "task.h"

namespace Hardware
{
bool CAN::addMotor(Motor &motor)
{
    if (motorCount_ >= MaxMotors)
        return false;

    const uint16_t id = motor.feedbackCanId();
    for (uint8_t i = 0; i < motorCount_; ++i)
    {
        if (motors_[i]->feedbackCanId() == id && (!motor.sharesFeedbackCanId() || !motors_[i]->sharesFeedbackCanId() ||
                                                  motors_[i]->motorId_ == motor.motorId_))
            return false;
    }

    CAN_FilterTypeDef filter    = {};
    filter.FilterIdHigh         = static_cast<uint32_t>(id) << 5;
    filter.FilterMaskIdHigh     = 0x7FF << 5;
    filter.FilterMaskIdLow      = 0x6;
    filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
    filter.FilterBank           = motorCount_ + 1;
    filter.FilterMode           = CAN_FILTERMODE_IDMASK;
    filter.FilterScale          = CAN_FILTERSCALE_32BIT;
    filter.FilterActivation     = CAN_FILTER_ENABLE;
    filter.SlaveStartFilterBank = 14;
    if (HAL_CAN_ConfigFilter(handle_, &filter) != HAL_OK)
        return false;

    motors_[motorCount_++] = &motor;
    return true;
}

void CAN::init()
{
    CAN_FilterTypeDef filter = {.FilterIdHigh         = 0x200 << 5,
                                .FilterIdLow          = 0,
                                .FilterMaskIdHigh     = 0x7F0 << 5,
                                .FilterMaskIdLow      = 0,
                                .FilterFIFOAssignment = CAN_FILTER_FIFO0,
                                .FilterBank           = 0,
                                .FilterMode           = CAN_FILTERMODE_IDMASK,
                                .FilterScale          = CAN_FILTERSCALE_32BIT,
                                .FilterActivation     = CAN_FILTER_ENABLE,
                                .SlaveStartFilterBank = 14};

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
    while (HAL_CAN_GetRxFifoFillLevel(handle_, CAN_RX_FIFO0) > 0)
    {
        if (HAL_CAN_GetRxMessage(handle_, CAN_RX_FIFO0, &header, data) == HAL_OK)
        {
            for (uint8_t i = 0; i < motorCount_; ++i)
            {
                if (motors_[i]->receiveFrame(header, data))
                {
                    break;
                }
            }
        }
    }
}

// HAL_StatusTypeDef CAN::sendMotorCommand(uint32_t frameId, uint8_t motorId, int16_t output)
// {
//     uint8_t data[8]      = {};
//     const uint8_t slot   = static_cast<uint8_t>((motorId - 1) % 4);
//     const uint8_t offset = static_cast<uint8_t>(slot * 2);

//     data[offset]     = static_cast<uint8_t>(output >> 8);
//     data[offset + 1] = static_cast<uint8_t>(output);

//     return addTxFrame(frameId, data, 8);
// }

HAL_StatusTypeDef CAN::addTxFrame(uint32_t frameId, const uint8_t *data, uint8_t length)
{
    if (data == nullptr || length > 8)
        return HAL_ERROR;

    if (HAL_CAN_GetTxMailboxesFreeLevel(handle_) == 0)
        return HAL_ERROR;

    taskENTER_CRITICAL();
    // if (txFrameCount_ >= MaxTxFrames)
    // {
    //     taskEXIT_CRITICAL();
    //     return HAL_ERROR;  // 队列已满
    // }

    // txFrames_[txHead_].id     = frameId;
    // txFrames_[txHead_].length = length;
    // memcpy(txFrames_[txHead_].data, data, length);

    uint32_t mailbox;
    CAN_TxHeaderTypeDef header = {};
    header.StdId               = frameId;
    header.IDE                 = CAN_ID_STD;
    header.RTR                 = CAN_RTR_DATA;
    header.DLC                 = length;
    header.TransmitGlobalTime  = DISABLE;

    HAL_CAN_AddTxMessage(handle_, &header, data, &mailbox);
    taskEXIT_CRITICAL();

    return HAL_OK;
}

void CAN::update()
{
    while (txFrameCount_ > 0 && HAL_CAN_GetTxMailboxesFreeLevel(handle_) > 0)
    {
        taskENTER_CRITICAL();
        if (txFrameCount_ == 0)  // 双重检查
        {
            taskEXIT_CRITICAL();
            break;
        }

        TxFrame txFrame = txFrames_[txTail_];
        txTail_         = (txTail_ + 1) % MaxTxFrames;
        txFrameCount_--;
        taskEXIT_CRITICAL();

        uint32_t mailbox;
        CAN_TxHeaderTypeDef header = {};
        header.StdId               = txFrame.id;
        header.IDE                 = CAN_ID_STD;
        header.RTR                 = CAN_RTR_DATA;
        header.DLC                 = txFrame.length;
        header.TransmitGlobalTime  = DISABLE;

        HAL_CAN_AddTxMessage(handle_, &header, txFrame.data, &mailbox);
    }
}

void CAN::clearMailBox()
{
    HAL_CAN_AbortTxRequest(handle_, CAN_TX_MAILBOX0);
    HAL_CAN_AbortTxRequest(handle_, CAN_TX_MAILBOX1);
    HAL_CAN_AbortTxRequest(handle_, CAN_TX_MAILBOX2);
}

bool Motor::receiveFrame(const CAN_RxHeaderTypeDef &header, const uint8_t data[8])
{
    if (header.IDE != CAN_ID_STD || header.RTR != CAN_RTR_DATA || header.DLC != 8 || header.StdId != feedbackCanId())
        return false;

    feedback_.id_          = header.StdId;
    feedback_.angle_       = (data[0] << 8) | data[1];
    feedback_.speed_       = (data[2] << 8) | data[3];
    feedback_.current_     = (data[4] << 8) | data[5];
    feedback_.temperature_ = data[6];

    markFrameReceived();
    return true;
}

void Motor::markFrameReceived()
{
    clock_.resetTimer();
    receivedFeedback_ = true;
}

void Motor::updateConnectStatus() { isConnected_ = receivedFeedback_ && clock_.timeIt() < 200; }

}  // namespace Hardware
