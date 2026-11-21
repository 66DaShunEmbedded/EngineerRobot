#include "global_event.hpp"

#include "FreeRTOS.h"
#include "chassis_task.hpp"
#include "main.h"
#include "math.h"
#include "robot_arm.hpp"
#include "task.h"
#include "usart.h"
#define clamp(x, min, max) ((x) < (min) ? (min) : ((x) > (max) ? (max) : (x)))

namespace MainTask
{

#define unclamp(x, value) ((-value) < x && x < value ? 0 : x)
Control::ChassisController chassis({0.075, 0.205, 0.15, {false, false, false, false}}, &devices.canbus);
RobotArmController arm(devices.arm_hand, devices.arm_roll, devices.arm_pitch, &devices.canbus);
bool inited = false;

void RxCompleteCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if (huart == &huart3)
    {
        devices.ibus.DecodeDMA(Size);
    }
}

Hardware::Motor::Feedback *feedback    = &devices.arm_roll.feedback_;
Hardware::DMJ4310::Feedback *feedback2 = &devices.arm_pitch.dmFeedback;

bool enabled               = false;
bool released              = true;
uint8_t arm_attitude_index = 0;

void remoterToMotorTask(void *parameter)
{
    (void)parameter;

    auto last = xTaskGetTickCount();

    chassis.setWheelMotors(&devices.wheel_1, &devices.wheel_2, &devices.wheel_3, &devices.wheel_4);

    while (1)
    {
        if (!inited)
        {
            vTaskDelayUntil(&last, pdMS_TO_TICKS(1));
            continue;
        }
        chassis.Update();

        double vx, vy, wz;

        if (enabled && released && devices.ibus.current_state == Hardware::OK)
        {
            vx = (float)(unclamp(devices.ibus.channels[2] - 1500, 10)) / 500.0;
            vy = -(float)(unclamp(devices.ibus.channels[0] - 1500, 10)) / 500.0;
            wz = -(float)(unclamp(devices.ibus.channels[3] - 1500, 10)) / 500.0;
        }
        else
        {
            vx = 0.0;
            vy = 0.0;
            wz = 0.0;
        }

        chassis.setTargetVelocity(vx, vy, wz);
        vTaskDelayUntil(&last, pdMS_TO_TICKS(1));
    }
}

void armTask(void *parameter)
{
    (void)parameter;

    devices.arm_pitch.enable();

    while (1)
    {
        arm.update();
        if (!inited)
        {
            vTaskDelay(pdMS_TO_TICKS(5));
            continue;
        }

        if (devices.arm_pitch.dmFeedback.state != 1 && devices.arm_pitch.isConnected())
        {
            devices.arm_pitch.clearFault();
            HAL_CAN_Stop(&hcan);
            HAL_CAN_Start(&hcan);
            devices.arm_pitch.enable();
        }
        else if (!devices.arm_pitch.isConnected())
        {
            devices.arm_pitch.disable();
        }

        if (enabled && released && devices.ibus.current_state == Hardware::OK)
        {
            chassis.config_.k              = 1.0f;
            DIR dir                        = DIR::MID;
            static DIR roll_dir            = DIR::MID;
            static uint32_t cnt_dir        = 0;
            static uint16_t last_channel_4 = devices.ibus.channels[4];
            float delta                    = last_channel_4 - devices.ibus.channels[4];
            if (delta < -10)
            {
                dir = DIR::RIGHT;
            }
            else if (delta > 10)
            {
                dir = DIR::LEFT;
            }
            last_channel_4 = devices.ibus.channels[4];
            if (devices.ibus.channels[8] > 1975)
            {
                roll_dir = DIR::MID;
                cnt_dir  = 0;
                if (devices.ibus.channels[6] > 1975)
                    arm.setAttitudes(2);
                else if (devices.ibus.channels[7] > 1975)
                    arm.setAttitudes(3);
                else
                {
                    arm.setAttitudes(4);
                    chassis.config_.k = 2.2f;
                }
            }
            else if (devices.ibus.channels[8] < 1025)
            {
                dir      = DIR::MID;
                roll_dir = DIR::MID;
                cnt_dir  = 0;
                if (devices.ibus.channels[5] < 1200)
                {
                    arm.setAttitudes(5);
                    arm.picking_golden_ore = true;
                }
                else
                    arm.setAttitudes(0);
            }
            else
            {
                if (arm.picking_golden_ore)
                    arm.setAttitudes(6);
                else
                    arm.setAttitudes(1);
                if (dir != DIR::MID && dir != roll_dir)
                {
                    roll_dir = dir;
                    cnt_dir  = 0;
                }
                if (roll_dir != DIR::MID)
                {
                    if (cnt_dir < 20)
                        cnt_dir++;
                    if (cnt_dir < 20)
                        arm.setPitch(attitudes[1][0]);
                    else
                    {
                        arm.setPitch(attitudes[1][0] - 0.5);
                        if (roll_dir == DIR::LEFT)
                            arm.setRoll(1.47);
                        if (roll_dir == DIR::RIGHT)
                            arm.setRoll(-1.37);
                    }
                }
            }

            if (devices.ibus.channels[9] > 1800)
                arm.releases();
            else
                arm.catches();

            if (fabs(devices.ibus.channels[0] - 1500) < 20)
            {
                if (devices.ibus.channels[1] > 1900)
                {
                    arm.setPitch(arm.pitch + 0.01f);
                }
                else if (devices.ibus.channels[1] < 1100)
                {
                    arm.setPitch(arm.pitch - 0.01f);
                }
            }
        }
        vTaskDelay(pdMS_TO_TICKS(5));
    }
}

void remoterTask(void *parameter)
{
    HAL_UART_RegisterRxEventCallback(&huart3, RxCompleteCallback);
    devices.ibus.Init();

    while (1)
    {
        devices.ibus.update();
        if (devices.ibus.channels[0] < 1010 && devices.ibus.channels[1] < 1010 && devices.ibus.channels[2] < 1010 &&
            devices.ibus.channels[3] > 1975)
        {
            if (released)
            {
                enabled  = !enabled;
                released = false;
            }
        }
        else if (fabsf(devices.ibus.channels[0] - 1500) < 10 && fabsf(devices.ibus.channels[1] - 1500) < 10 &&
                 fabsf(devices.ibus.channels[2] - 1500) < 10 && fabsf(devices.ibus.channels[3] - 1500) < 10)
        {
            released = true;
        }

        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

TaskHandle_t canBusTaskHandle = nullptr;

void canBusTask(void *parameter)
{
    devices.canbus.addMotor(devices.wheel_1);
    devices.canbus.addMotor(devices.wheel_2);
    devices.canbus.addMotor(devices.wheel_3);
    devices.canbus.addMotor(devices.wheel_4);
    devices.canbus.addMotor(devices.arm_hand);
    devices.canbus.addMotor(devices.arm_roll);
    devices.canbus.addMotor(devices.arm_pitch);
    devices.canbus.init();

    devices.arm_pitch.clearFault();
    devices.arm_pitch.disable();
    inited = true;

    while (1)
    {
        // devices.canbus.update();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan) { devices.canbus.handleRxInterrupt(hcan); }

}  // namespace MainTask
