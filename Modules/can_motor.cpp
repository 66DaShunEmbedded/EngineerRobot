
#include "can_motor.hpp"

namespace CanMotor
{
bool CAN::addMotor(Motor &motor)
{
    const uint16_t id = motor.feedbackCanId();
    for (uint8_t i = 0; i < motorCount_; ++i)
    {
        if (motors_[i]->feedbackCanId() == id)
            return false;
    }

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
    if (header.StdId != feedbackCanId())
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
}  // namespace CanMotor