#include "dm_j4310.hpp"

#include <string.h>

namespace
{
bool inRange(float value, float bound) { return value >= -bound && value <= bound; }

uint32_t encode(float value, float limit, uint32_t maxValue)
{
    return static_cast<uint32_t>((value / limit * 0.5f + 0.5f) * maxValue);
}

float decode(uint32_t value, float limit, uint32_t maxValue)
{
    return (static_cast<float>(value) / maxValue * 2.0f - 1.0f) * limit;
}

void putFloat(uint8_t *data, float value)
{
    uint32_t bits;
    memcpy(&bits, &value, sizeof(bits));
    for (uint8_t i = 0; i < 4; ++i)
        data[i] = static_cast<uint8_t>(bits >> (8 * i));
}
}  // namespace

namespace Hardware
{

void DMJ4310::update()
{
    updateConnectStatus();
    if (!isConnected())
        disable();
}

bool DMJ4310::receiveFrame(const CAN_RxHeaderTypeDef &header, const uint8_t data[8])
{
    if (header.IDE != CAN_ID_STD || header.RTR != CAN_RTR_DATA || header.DLC != 8 || header.StdId != masterId_ ||
        (data[0] & 0x0F) != motorId_)
        return false;

    const uint32_t position     = (static_cast<uint32_t>(data[1]) << 8) | data[2];
    const uint32_t velocity     = (static_cast<uint32_t>(data[3]) << 4) | (data[4] >> 4);
    const uint32_t torque       = (static_cast<uint32_t>(data[4] & 0x0F) << 8) | data[5];
    dmFeedback.position         = decode(position, limits_.position, 0xFFFF);
    dmFeedback.velocity         = decode(velocity, limits_.velocity, 0xFFF);
    dmFeedback.torque           = decode(torque, limits_.torque, 0xFFF);
    dmFeedback.state            = data[0] >> 4;
    dmFeedback.mosTemperature   = data[6];
    dmFeedback.rotorTemperature = data[7];
    markFrameReceived();
    return true;
}

HAL_StatusTypeDef DMJ4310::sendSpecial(uint8_t command)
{
    const uint8_t data[8] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, command};
    return can_.addTxFrame(motorId_ + static_cast<uint16_t>(mode_), data, 8);
}

HAL_StatusTypeDef DMJ4310::enable() { return sendSpecial(0xFC); }
HAL_StatusTypeDef DMJ4310::disable() { return sendSpecial(0xFD); }
HAL_StatusTypeDef DMJ4310::clearFault() { return sendSpecial(0xFB); }
HAL_StatusTypeDef DMJ4310::setZeroPosition() { return sendSpecial(0xFE); }

HAL_StatusTypeDef DMJ4310::sendMit(float position, float velocity, float kp, float kd, float torque)
{
    if (mode_ != Mode::MIT || !inRange(position, limits_.position) || !inRange(velocity, limits_.velocity) ||
        !inRange(torque, limits_.torque) || kd == 0)
        return HAL_ERROR;

    const uint32_t p      = encode(position, limits_.position, 0xFFFF);
    const uint32_t v      = encode(velocity, limits_.velocity, 0xFFF);
    const uint32_t k_p    = static_cast<uint32_t>(kp / 500.0f * 0xFFF);
    const uint32_t k_d    = static_cast<uint32_t>(kd / 5.0f * 0xFFF);
    const uint32_t t      = encode(torque, limits_.torque, 0xFFF);
    const uint8_t data[8] = {static_cast<uint8_t>(p >> 8),
                             static_cast<uint8_t>(p),
                             static_cast<uint8_t>(v >> 4),
                             static_cast<uint8_t>((v << 4) | (k_p >> 8)),
                             static_cast<uint8_t>(k_p),
                             static_cast<uint8_t>(k_d >> 4),
                             static_cast<uint8_t>((k_d << 4) | (t >> 8)),
                             static_cast<uint8_t>(t)};
    return can_.addTxFrame(motorId_, data, 8);
}

HAL_StatusTypeDef DMJ4310::sendPositionVelocity(float position, float velocity)
{
    if (mode_ != Mode::PositionVelocity || velocity < 0.0f)
        return HAL_ERROR;
    uint8_t data[8];
    putFloat(data, position);
    putFloat(data + 4, velocity);
    return can_.addTxFrame(motorId_ + static_cast<uint16_t>(mode_), data, 8);
}

HAL_StatusTypeDef DMJ4310::sendVelocity(float velocity)
{
    if (mode_ != Mode::Velocity)
        return HAL_ERROR;
    uint8_t data[4];
    putFloat(data, velocity);
    return can_.addTxFrame(motorId_ + static_cast<uint16_t>(mode_), data, 4);
}
}  // namespace Hardware
