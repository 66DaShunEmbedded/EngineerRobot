#pragma once

#include "dm_j4310_control.hpp"

namespace Modules
{

struct J4310TaskConfig
{
    DMJ4310Config motor{};

    uint32_t startup_timeout_ms = 0;
    uint32_t period_ms = 2;

    uint8_t enabled_status_code = 0xFFU;
};

enum class J4310RequestResult
{
    None,
    StartAccepted,
    StartRejected,
    CommandAccepted,
    CommandRejected
};

struct J4310Snapshot
{
    DMJ4310Feedback feedback{};

    DMJ4310State state = DMJ4310State::Disabled;
    DMJ4310StopReason stop_reason = DMJ4310StopReason::None;

    bool online = false;

    J4310RequestResult last_request_result =
        J4310RequestResult::None;

    uint32_t processed_request_count = 0;
};

bool StartJ4310Task(
    const J4310TaskConfig &config,
    DMCanSendFunction send_function);

bool RequestJ4310Start(const DMJ4310Command &command);
bool RequestJ4310Command(const DMJ4310Command &command);
void RequestJ4310Stop();

bool PushJ4310FeedbackFromISR(const DMCanFrame &frame);

void ReportJ4310CanFaultFromISR(DMJ4310StopReason reason);

J4310Snapshot GetJ4310Snapshot();

}  // namespace Modules