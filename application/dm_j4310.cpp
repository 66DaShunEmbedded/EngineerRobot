#include "dm_j4310.hpp"
#include <cmath>

namespace Modules
{

DMJ4310::DMJ4310(const DMJ4310Config &config,
                 DMCanSendFunction send_function)
    : config_(config),
      send_function_(send_function),
      feedback_{}
{
}

DMJ4310Feedback DMJ4310::getFeedback() const
{
    return feedback_;
}

bool DMJ4310::isOnline(uint32_t now_ms) const
{
    if (!feedback_.received)
    {
        return false;
    }

    return static_cast<uint32_t>(now_ms - feedback_.last_rx_ms)
           < config_.timeout_ms;
}

bool DMJ4310::onReceive(const DMCanFrame &frame,
                        uint32_t now_ms)
{
    if (frame.id != config_.feedback_id || frame.length != 8U)
    {
        return false;
    }

    const uint8_t *data = frame.data;

    if ((data[0] & 0x0FU) != (config_.motor_id & 0x0FU))
    {
        return false;
    }

    if (!std::isfinite(config_.position_max) ||
        !std::isfinite(config_.velocity_max) ||
        !std::isfinite(config_.torque_max) ||
        config_.position_max <= 0.0f ||
        config_.velocity_max <= 0.0f ||
        config_.torque_max <= 0.0f)
    {
        return false;
    }

    const uint16_t position_raw =
        (static_cast<uint16_t>(data[1]) << 8) | data[2];

    const uint16_t velocity_raw =
        (static_cast<uint16_t>(data[3]) << 4) |
        (data[4] >> 4);

    const uint16_t torque_raw =
        (static_cast<uint16_t>(data[4] & 0x0FU) << 8) |
        data[5];

    DMJ4310Feedback next{};

    next.position_rad =
        (static_cast<float>(position_raw) / 65535.0f * 2.0f - 1.0f)
        * config_.position_max;

    next.velocity_rad_s =
        (static_cast<float>(velocity_raw) / 4095.0f * 2.0f - 1.0f)
        * config_.velocity_max;

    next.torque_nm =
        (static_cast<float>(torque_raw) / 4095.0f * 2.0f - 1.0f)
        * config_.torque_max;

    next.status_code = data[0] >> 4;
    next.mos_temperature = data[6];
    next.motor_temperature = data[7];

    next.last_rx_ms = now_ms;
    next.received = true;

    feedback_ = next;
    return true;
}

bool DMJ4310::sendSpecialCommand(uint8_t command)
{
    if (send_function_ == nullptr || config_.motor_id > 0x7FFU)
    {
        return false;
    }

    DMCanFrame frame{};
    frame.id = config_.motor_id;
    frame.length = 8U;

    for (uint8_t i = 0; i < 7U; ++i)
    {
        frame.data[i] = 0xFFU;
    }

    frame.data[7] = command;

    return send_function_(frame);
}

bool DMJ4310::enable()
{
    return sendSpecialCommand(0xFCU);
}

bool DMJ4310::disable()
{
    return sendSpecialCommand(0xFDU);
}

bool DMJ4310::sendMIT(float position_rad,
                      float velocity_rad_s,
                      float kp,
                      float kd,
                      float torque_nm)
{
    if (send_function_ == nullptr || config_.motor_id > 0x7FFU)
    {
        return false;
    }

    if (!std::isfinite(config_.position_max) ||
        !std::isfinite(config_.velocity_max) ||
        !std::isfinite(config_.torque_max) ||
        config_.position_max <= 0.0f ||
        config_.velocity_max <= 0.0f ||
        config_.torque_max <= 0.0f)
    {
        return false;
    }

    if (!std::isfinite(position_rad) ||
        !std::isfinite(velocity_rad_s) ||
        !std::isfinite(kp) ||
        !std::isfinite(kd) ||
        !std::isfinite(torque_nm) ||
        std::fabs(position_rad) > config_.position_max ||
        std::fabs(velocity_rad_s) > config_.velocity_max ||
        std::fabs(torque_nm) > config_.torque_max ||
        kp < 0.0f || kp > 500.0f ||
        kd < 0.0f || kd > 5.0f)
    {
        return false;
    }

    const uint16_t p = static_cast<uint16_t>(
        (position_rad / config_.position_max + 1.0f)
        * 0.5f * 65535.0f);

    const uint16_t v = static_cast<uint16_t>(
        (velocity_rad_s / config_.velocity_max + 1.0f)
        * 0.5f * 4095.0f);

    const uint16_t t = static_cast<uint16_t>(
        (torque_nm / config_.torque_max + 1.0f)
        * 0.5f * 4095.0f);

    const uint16_t kp_raw =
        static_cast<uint16_t>(kp / 500.0f * 4095.0f);

    const uint16_t kd_raw =
        static_cast<uint16_t>(kd / 5.0f * 4095.0f);

    DMCanFrame frame{};
    frame.id = config_.motor_id;
    frame.length = 8U;

    frame.data[0] = static_cast<uint8_t>(p >> 8);
    frame.data[1] = static_cast<uint8_t>(p & 0xFFU);
    frame.data[2] = static_cast<uint8_t>(v >> 4);
    frame.data[3] = static_cast<uint8_t>(
        ((v & 0x0FU) << 4) | (kp_raw >> 8));
    frame.data[4] = static_cast<uint8_t>(kp_raw & 0xFFU);
    frame.data[5] = static_cast<uint8_t>(kd_raw >> 4);
    frame.data[6] = static_cast<uint8_t>(
        ((kd_raw & 0x0FU) << 4) | (t >> 8));
    frame.data[7] = static_cast<uint8_t>(t & 0xFFU);

    bool special_prefix = true;

    for (uint8_t i = 0; i < 7U; ++i)
    {
        if (frame.data[i] != 0xFFU)
        {
            special_prefix = false;
            break;
        }
    }

    if (special_prefix)
    {
        return false;
    }

    return send_function_(frame);
}

bool DMJ4310::hasFault() const
{
    if (!feedback_.received)
    {
        return false;
    }

    return feedback_.status_code >= 0x08U;
}

}  // namespace Modules