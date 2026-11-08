#include "device.hpp"

namespace
{

Hardware::IBUSDecoder ibus(&huart3);
Hardware::CAN canbus(&hcan);

Hardware::M3508 fl(canbus, 1);
Hardware::M3508 fr(canbus, 4);
Hardware::M3508 bl(canbus, 2);
Hardware::M3508 br(canbus, 3);

Hardware::GM6020 motor4(canbus, 2);
Hardware::M3508 motor5(canbus, 5);
Hardware::DMJ4310 dmJ4310(canbus, 1, 0x16, {3.14159f, 30.0f, 10.0f}, Hardware::DMJ4310::Mode::MIT);
}  // namespace

Device devices({canbus, fl, fr, bl, br, motor5, motor4, dmJ4310, ibus});

// }  // namespace device