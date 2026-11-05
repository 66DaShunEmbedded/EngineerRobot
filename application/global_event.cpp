#include "global_event.hpp"

#include "FreeRTOS.h"
#include "can_motor.hpp"
#include "chassis_task.hpp"
#include "gm6020.hpp"
#include "ibus.hpp"
#include "m3508.hpp"
#include "main.h"
#include "task.h"
#define unclamp(x, value) ((-value) < x && x < value ? 0 : x)

Modules::IBUSDecoder ibus(&huart3);
CanMotor::CAN canbus(&hcan);
ChassisController chassis({0.075, 0.205, 0.15, {false, false, false, false}});

MOTOR::M3508 fl(canbus, 1);
MOTOR::M3508 fr(canbus, 4);
MOTOR::M3508 bl(canbus, 2);
MOTOR::M3508 br(canbus, 3);

MOTOR::GM6020 motor4(canbus, 5);
MOTOR::M3508 motor5(canbus, 2);

void RxCompleteCallback(UART_HandleTypeDef *huart, uint16_t Size)
{
    if (huart == &huart3)
    {
        ibus.DecodeDMA(Size);
    }
}

void remoterToMotorTask(void *parameter)
{
    (void)parameter;
    canbus.init();
    canbus.addMotor(fl);
    canbus.addMotor(fr);
    canbus.addMotor(bl);
    canbus.addMotor(br);

    chassis.setWheelMotors(&fl, &fr, &bl, &br);

    while (1)
    {
        chassis.Update();

        double vx, vy, wz;
        if (ibus.channels[6] == 1000 && ibus.current_state == Modules::OK)
        {
            vx = (float)(unclamp(ibus.channels[2] - 1500, 10)) / 500.0;
            vy = -(float)(unclamp(ibus.channels[0] - 1500, 10)) / 500.0;
            wz = -(float)(unclamp(ibus.channels[3] - 1500, 10)) / 500.0;
        }
        else
        {
            vx = 0.0;
            vy = 0.0;
            wz = 0.0;
        }

        chassis.setTargetVelocity(vx, vy, wz);

        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void testM3508Task(void *parameter)
{
    (void)parameter;

    canbus.init();
    canbus.addMotor(motor5);
    motor5.setTargetRpm(1000);
    while (1)
    {
        motor5.update();
        vTaskDelay(pdMS_TO_TICKS(1));
    }
}

void remoterTask(void *parameter)
{
    HAL_UART_RegisterRxEventCallback(&huart3, RxCompleteCallback);
    ibus.Init();

    while (1)
    {
        ibus.update();
        vTaskDelay(pdMS_TO_TICKS(10));
    }
}

extern "C" void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan) { canbus.handleRxInterrupt(hcan); }