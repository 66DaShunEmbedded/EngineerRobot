#include "dm_j4310_can.hpp"

#include "can.h"

#include "dm_j4310_task.hpp"

namespace Modules
{

bool SendJ4310Can(const DMCanFrame &frame)
{
    if (frame.id > 0x7FFU || frame.length > 8U)
    {
        return false;
    }

    if (HAL_CAN_GetState(&hcan) != HAL_CAN_STATE_LISTENING)
    {
        return false;
    }

    bool is_disable =
        frame.length == 8U &&
        frame.data[7] == 0xFDU;

    for (uint8_t i = 0; i < 7U && is_disable; ++i)
    {
        if (frame.data[i] != 0xFFU)
        {
            is_disable = false;
        }
    }

    if (is_disable)
    {
        const uint32_t all_mailboxes =
            CAN_TX_MAILBOX0 |
            CAN_TX_MAILBOX1 |
            CAN_TX_MAILBOX2;

        if (HAL_CAN_IsTxMessagePending(
                &hcan,
                all_mailboxes) != 0U)
        {
            HAL_CAN_AbortTxRequest(
                &hcan,
                all_mailboxes);

            return false;
        }
    }

    if (HAL_CAN_GetTxMailboxesFreeLevel(&hcan) == 0U)
    {
        return false;
    }

    CAN_TxHeaderTypeDef header{};
    header.StdId = frame.id;
    header.IDE = CAN_ID_STD;
    header.RTR = CAN_RTR_DATA;
    header.DLC = frame.length;
    header.TransmitGlobalTime = DISABLE;

    uint8_t data[8] = {};

    for (uint8_t i = 0; i < frame.length; ++i)
    {
        data[i] = frame.data[i];
    }

    uint32_t mailbox = 0;

    return HAL_CAN_AddTxMessage(
               &hcan,
               &header,
               data,
               &mailbox) == HAL_OK;
}

bool InitJ4310Can(uint16_t feedback_id)
{
    if (feedback_id > 0x7FFU)
    {
        return false;
    }

    if (HAL_CAN_GetState(&hcan) != HAL_CAN_STATE_READY)
    {
        return false;
    }

    CAN_FilterTypeDef filter{};

    filter.FilterBank = 0U;
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;

    filter.FilterIdHigh =
        static_cast<uint32_t>(feedback_id) << 5;
    filter.FilterIdLow = 0U;

    filter.FilterMaskIdHigh = 0xFFE0U;
    filter.FilterMaskIdLow = 0x0006U;

    filter.FilterFIFOAssignment = CAN_RX_FIFO0;
    filter.FilterActivation = ENABLE;
    filter.SlaveStartFilterBank = 14U;

    if (HAL_CAN_ConfigFilter(&hcan, &filter) != HAL_OK)
    {
        return false;
    }

    if (HAL_CAN_Start(&hcan) != HAL_OK)
    {
        return false;
    }

    if (HAL_CAN_ActivateNotification(
            &hcan,
            CAN_IT_RX_FIFO0_MSG_PENDING |
            CAN_IT_RX_FIFO0_OVERRUN |
            CAN_IT_BUSOFF |
            CAN_IT_LAST_ERROR_CODE |
            CAN_IT_ERROR) != HAL_OK)
    {
        HAL_CAN_Stop(&hcan);
        return false;
    }

    return true;
}

}  // namespace Modules

extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(
    CAN_HandleTypeDef *can)
{
    if (can != &hcan)
    {
        return;
    }

    for (uint8_t i = 0; i < 3U; ++i)
    {
        if (HAL_CAN_GetRxFifoFillLevel(
                can,
                CAN_RX_FIFO0) == 0U)
        {
            break;
        }

        CAN_RxHeaderTypeDef header{};
        uint8_t data[8] = {};

        if (HAL_CAN_GetRxMessage(
                can,
                CAN_RX_FIFO0,
                &header,
                data) != HAL_OK)
        {
            break;
        }

        if (header.IDE != CAN_ID_STD ||
            header.RTR != CAN_RTR_DATA ||
            header.DLC != 8U)
        {
            continue;
        }

        Modules::DMCanFrame frame{};
        frame.id = static_cast<uint16_t>(header.StdId);
        frame.length = 8U;

        for (uint8_t j = 0; j < 8U; ++j)
        {
            frame.data[j] = data[j];
        }

        Modules::PushJ4310FeedbackFromISR(frame);
    }
}

extern "C" void HAL_CAN_ErrorCallback(
    CAN_HandleTypeDef *can)
{
    if (can != &hcan)
    {
        return;
    }

    const uint32_t error = HAL_CAN_GetError(can);

    if ((error & HAL_CAN_ERROR_RX_FOV0) != 0U)
    {
        Modules::ReportJ4310CanFaultFromISR(
            Modules::DMJ4310StopReason::CanRxOverflow);
    }
    else if (error != HAL_CAN_ERROR_NONE)
    {
        Modules::ReportJ4310CanFaultFromISR(
            Modules::DMJ4310StopReason::CanBusError);
    }
}