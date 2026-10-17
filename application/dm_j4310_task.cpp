#include "dm_j4310_task.hpp"

#include "FreeRTOS.h"
#include "main.h"
#include "queue.h"
#include "task.h"
#include <cmath>
#include "dm_j4310_debug.hpp"

namespace Modules
{
namespace
{

constexpr UBaseType_t kRequestQueueLength = 8U;
constexpr UBaseType_t kFeedbackQueueLength = 16U;
constexpr uint32_t kTaskStackDepth = 512U;

enum class RequestType
{
    Start,
    SetCommand
};

struct ControlRequest
{
    RequestType type = RequestType::Start;
    DMJ4310Command command{};
};

struct ReceivedFrame
{
    DMCanFrame frame{};
    uint32_t received_ms = 0;
};


StaticQueue_t request_queue_storage;

alignas(ControlRequest)
uint8_t request_queue_buffer[
    kRequestQueueLength * sizeof(ControlRequest)]{};

QueueHandle_t request_queue = nullptr;

StaticQueue_t feedback_queue_storage;

alignas(ReceivedFrame)
uint8_t feedback_queue_buffer[
    kFeedbackQueueLength * sizeof(ReceivedFrame)]{};

QueueHandle_t feedback_queue = nullptr;

StackType_t task_stack[kTaskStackDepth];
StaticTask_t task_tcb;
TaskHandle_t task_handle = nullptr;

DMJ4310 *task_motor = nullptr;
DMJ4310Control *task_control = nullptr;

TickType_t task_period_ticks = 1U;

uint16_t feedback_can_id = 0;
bool task_ready = false;
bool stop_pending = false;
bool feedback_overflow = false;

DMJ4310StopReason pending_can_fault =
    DMJ4310StopReason::None;

J4310Snapshot published_snapshot{};

void J4310Task(void *parameters)
{
    static_cast<void>(parameters);

    TickType_t last_wake = xTaskGetTickCount();

    J4310RequestResult last_request_result =
    J4310RequestResult::None;

    uint32_t processed_request_count = 0;

    while (true)
    {
        ReceivedFrame received{};

        for (UBaseType_t i = 0;
             i < kFeedbackQueueLength;
             ++i)
        {
            if (xQueueReceive(
                    feedback_queue,
                    &received,
                    0) != pdPASS)
            {
                break;
            }

            const bool accepted = task_motor->onReceive(
                received.frame,
                received.received_ms);

            if (accepted && task_motor->hasFault())
            {
                task_control->reportFault(
                    DMJ4310StopReason::MotorFault);
            }
        }

        bool requested_stop;
        bool overflow;
        DMJ4310StopReason can_fault;

        taskENTER_CRITICAL();
        requested_stop = stop_pending;
        overflow = feedback_overflow;
        can_fault = pending_can_fault;

        stop_pending = false;
        feedback_overflow = false;
        pending_can_fault = DMJ4310StopReason::None;
        taskEXIT_CRITICAL();

        if (requested_stop)
        {
            task_control->stop();
            xQueueReset(request_queue);
        }

        if (overflow)
        {
            task_control->reportFault(
                DMJ4310StopReason::FeedbackQueueOverflow);

            xQueueReset(request_queue);
        }

        if (can_fault != DMJ4310StopReason::None)
        {
            task_control->reportFault(can_fault);
            xQueueReset(request_queue);
        }

        if (!requested_stop &&
            !overflow &&
            can_fault == DMJ4310StopReason::None)
        {
            ControlRequest request{};

            for (UBaseType_t i = 0;
                 i < kRequestQueueLength;
                 ++i)
            {
                if (xQueueReceive(
                        request_queue,
                        &request,
                        0) != pdPASS)
                {
                    break;
                }

                const uint32_t now_ms = HAL_GetTick();

                if (request.type == RequestType::Start)
                {
                    const bool accepted = task_control->start(
                        request.command,
                        now_ms);

                    last_request_result = accepted
                        ? J4310RequestResult::StartAccepted
                        : J4310RequestResult::StartRejected;
                }
                else
                {
                    const bool accepted = task_control->setCommand(
                        request.command);

                    last_request_result = accepted
                        ? J4310RequestResult::CommandAccepted
                        : J4310RequestResult::CommandRejected;
                }

                ++processed_request_count;
            }
        }

        const uint32_t now_ms = HAL_GetTick();

        HandleJ4310Debug(*task_control, now_ms);

        task_control->update(now_ms);

        J4310Snapshot snapshot{};
        snapshot.feedback = task_motor->getFeedback();
        snapshot.state = task_control->getState();
        snapshot.stop_reason = task_control->getStopReason();
        snapshot.online = task_motor->isOnline(now_ms);
        snapshot.last_request_result = last_request_result;
        snapshot.processed_request_count = processed_request_count;
        PublishJ4310Debug(snapshot);

        taskENTER_CRITICAL();
        published_snapshot = snapshot;
        taskEXIT_CRITICAL();

        vTaskDelayUntil(
            &last_wake,
            task_period_ticks);
    }
}

}  // namespace

J4310Snapshot GetJ4310Snapshot()
{
    J4310Snapshot snapshot{};

    taskENTER_CRITICAL();
    snapshot = published_snapshot;
    taskEXIT_CRITICAL();

    return snapshot;
}

void RequestJ4310Stop()
{
    taskENTER_CRITICAL();

    if (task_ready)
    {
        stop_pending = true;
    }

    taskEXIT_CRITICAL();
}

bool RequestJ4310Start(const DMJ4310Command &command)
{
    ControlRequest request{};
    request.type = RequestType::Start;
    request.command = command;

    BaseType_t result = pdFAIL;

    taskENTER_CRITICAL();

    if (task_ready &&
    !stop_pending &&
    !feedback_overflow &&
    pending_can_fault == DMJ4310StopReason::None)
    {
        result = xQueueSend(request_queue, &request, 0);
    }

    taskEXIT_CRITICAL();

    return result == pdPASS;
}

bool RequestJ4310Command(const DMJ4310Command &command)
{
    ControlRequest request{};
    request.type = RequestType::SetCommand;
    request.command = command;

    BaseType_t result = pdFAIL;

    taskENTER_CRITICAL();

    if (task_ready &&
    !stop_pending &&
    !feedback_overflow &&
    pending_can_fault == DMJ4310StopReason::None)
    {
        result = xQueueSend(request_queue, &request, 0);
    }

    taskEXIT_CRITICAL();

    return result == pdPASS;
}

bool PushJ4310FeedbackFromISR(const DMCanFrame &frame)
{
    BaseType_t higher_priority_task_woken = pdFALSE;

    const UBaseType_t saved_mask =
        taskENTER_CRITICAL_FROM_ISR();

    const bool accepted =
        task_ready &&
        frame.id == feedback_can_id &&
        frame.length == 8U;

    taskEXIT_CRITICAL_FROM_ISR(saved_mask);

    if (!accepted)
    {
        return false;
    }

    ReceivedFrame received{};
    received.frame = frame;
    received.received_ms = HAL_GetTick();

    const BaseType_t result = xQueueSendFromISR(
        feedback_queue,
        &received,
        &higher_priority_task_woken);

    if (result != pdPASS)
    {
        const UBaseType_t overflow_mask =
            taskENTER_CRITICAL_FROM_ISR();

        feedback_overflow = true;

        taskEXIT_CRITICAL_FROM_ISR(overflow_mask);
    }

    portYIELD_FROM_ISR(higher_priority_task_woken);

    return result == pdPASS;
}

bool StartJ4310Task(
    const J4310TaskConfig &config,
    DMCanSendFunction send_function)
{
    static bool creation_attempted = false;

    if (send_function == nullptr ||
        config.motor.motor_id > 0x7FFU ||
        config.motor.feedback_id > 0x7FFU ||
        config.motor.timeout_ms == 0U ||
        config.motor.timeout_ms >= 0x80000000U ||
        config.startup_timeout_ms == 0U ||
        config.startup_timeout_ms >= 0x80000000U ||
        config.period_ms == 0U ||
        config.period_ms > 1000U)
    {
        return false;
    }

    if (!std::isfinite(config.motor.position_max) ||
        !std::isfinite(config.motor.velocity_max) ||
        !std::isfinite(config.motor.torque_max) ||
        config.motor.position_max <= 0.0f ||
        config.motor.velocity_max <= 0.0f ||
        config.motor.torque_max <= 0.0f)
    {
        return false;
    }

    if (config.enabled_status_code != 0xFFU &&
        config.enabled_status_code > 0x07U)
    {
        return false;
    }

    const TickType_t period_ticks =
        pdMS_TO_TICKS(config.period_ms);

    if (period_ticks == 0U)
    {
        return false;
    }

    taskENTER_CRITICAL();

    if (creation_attempted)
    {
        taskEXIT_CRITICAL();
        return false;
    }

    creation_attempted = true;
    taskEXIT_CRITICAL();

    static DMJ4310 motor(
        config.motor,
        send_function);

    static DMJ4310Control control(
        motor,
        config.startup_timeout_ms,
        config.enabled_status_code);

    request_queue = xQueueCreateStatic(
        kRequestQueueLength,
        sizeof(ControlRequest),
        request_queue_buffer,
        &request_queue_storage);

    feedback_queue = xQueueCreateStatic(
        kFeedbackQueueLength,
        sizeof(ReceivedFrame),
        feedback_queue_buffer,
        &feedback_queue_storage);

    if (request_queue == nullptr ||
        feedback_queue == nullptr)
    {
        return false;
    }

    task_motor = &motor;
    task_control = &control;
    task_period_ticks = period_ticks;

    taskENTER_CRITICAL();

    feedback_can_id = config.motor.feedback_id;
    stop_pending = false;
    feedback_overflow = false;
    pending_can_fault = DMJ4310StopReason::None;
    published_snapshot = J4310Snapshot{};

    task_handle = xTaskCreateStatic(
        J4310Task,
        "j4310",
        kTaskStackDepth,
        nullptr,
        tskIDLE_PRIORITY + 1U,
        task_stack,
        &task_tcb);

    task_ready = (task_handle != nullptr);

    taskEXIT_CRITICAL();

    return task_handle != nullptr;
}

void ReportJ4310CanFaultFromISR(DMJ4310StopReason reason)
{
    if (reason != DMJ4310StopReason::CanBusError &&
        reason != DMJ4310StopReason::CanRxOverflow)
    {
        return;
    }

    const UBaseType_t saved_mask =
        taskENTER_CRITICAL_FROM_ISR();

    if (task_ready &&
        pending_can_fault == DMJ4310StopReason::None)
    {
        pending_can_fault = reason;
    }

    taskEXIT_CRITICAL_FROM_ISR(saved_mask);
}

}  // namespace Modules