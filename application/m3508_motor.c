#include "m3508_motor.h"
#include "main.h"
extern CAN_HandleTypeDef hcan1;

M3508_MotorTypeDef m3508[M3508_NUM];

// CAN中断里面调用，解析电机回传数据包
void M3508_Motor_Data_Parse(uint32_t std_id, uint8_t *rx_buf)
{
  uint8_t motor_idx;
  if(std_id >= 0x201 && std_id <=0x204)
  {
    motor_idx = std_id - 0x201;
    m3508[motor_idx].encoder = (rx_buf[0] <<8) | rx_buf[1];
    m3508[motor_idx].speed_rpm = (rx_buf[2] <<8) | rx_buf[3];
    m3508[motor_idx].current = (rx_buf[4] <<8) | rx_buf[5];
    m3508[motor_idx].temp = rx_buf[6];
  }
}

// 发送4个M3508的电流指令
void M3508_Send_Current(int16_t iq1, int16_t iq2, int16_t iq3, int16_t iq4)
{
  CAN_TxHeaderTypeDef tx_header;
  uint8_t tx_data[8];
  uint32_t tx_mailbox;

  tx_header.StdId = 0x200;
  tx_header.IDE = CAN_ID_STD;
  tx_header.RTR = CAN_RTR_DATA;
  tx_header.DLC = 8;

  tx_data[0] = iq1 >> 8;
  tx_data[1] = iq1 & 0xFF;
  tx_data[2] = iq2 >> 8;
  tx_data[3] = iq2 & 0xFF;
  tx_data[4] = iq3 >> 8;
  tx_data[5] = iq3 & 0xFF;
  tx_data[6] = iq4 >> 8;
  tx_data[7] = iq4 & 0xFF;

  HAL_CAN_AddTxMessage(&hcan1, &tx_header, tx_data, &tx_mailbox);
}