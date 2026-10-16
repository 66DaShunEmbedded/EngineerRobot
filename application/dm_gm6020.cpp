#include "dm_gm6020.hpp"

// 外部引用全局CAN句柄，名字就叫 hcan (正确写法！)
extern CAN_HandleTypeDef hcan; 

// GM6020电机实例
GM6020_TypeDef gm6020;

// 过滤器配置结构体
CAN_FilterTypeDef gm6020Filter = {
    .FilterIdHigh = 0x205 << 5,
    .FilterIdLow = 0,
    .FilterMaskIdHigh = 0x7FF << 5,
    .FilterMaskIdLow = 0,
    .FilterFIFOAssignment = CAN_FILTER_FIFO0,
    .FilterBank = 0, // ⚠️ 修改：STM32F1的过滤器组通常是 0~13，改为 0 比较安全，避免和其他设备冲突
    .FilterMode = CAN_FILTERMODE_IDMASK,
    .FilterScale = CAN_FILTERSCALE_32BIT,
    .FilterActivation = CAN_FILTER_ENABLE,
    .SlaveStartFilterBank = 14
};

void GM6020_Init(CAN_HandleTypeDef *hcan)
{
    // 配置过滤器
    HAL_CAN_ConfigFilter(hcan, &gm6020Filter);
    // 开启FIFO0接收中断通知
    HAL_CAN_ActivateNotification(hcan, CAN_IT_RX_FIFO0_MSG_PENDING);
    // CAN启动HAL_CAN_Start一般放在main，这里不调用
}

void GM6020_Send(uint8_t id1, int16_t current1, uint8_t id2, int16_t current2)
{
    CAN_TxHeaderTypeDef txHeader;
    uint8_t can_tx_buf[8] = {0};
    uint32_t txMailbox = 0; 

    txHeader.StdId = 0x1FE;
    txHeader.ExtId = 0;
    txHeader.IDE = CAN_ID_STD;
    txHeader.RTR = CAN_RTR_DATA;
    txHeader.DLC = 8;
    txHeader.TransmitGlobalTime = DISABLE;

    // 打包电流数据 (强制转换为uint16_t后再移位，防止负数出错)
    uint8_t pos1 = (id1 - 1) % 4;
    uint16_t raw_current1 = (uint16_t)current1;
    can_tx_buf[pos1 * 2]     = (raw_current1 >> 8) & 0xFF;
    can_tx_buf[pos1 * 2 + 1] = raw_current1 & 0xFF;

    uint8_t pos2 = (id2 - 1) % 4;
    uint16_t raw_current2 = (uint16_t)current2;
    can_tx_buf[pos2 * 2]     = (raw_current2 >> 8) & 0xFF;
    can_tx_buf[pos2 * 2 + 1] = raw_current2 & 0xFF;

    // ⭐ 注意：这里用的是全局的 hcan，与你定义的名字一致
    HAL_CAN_AddTxMessage(&hcan, &txHeader, can_tx_buf, &txMailbox);
}

// 解析数据
void GM6020_ParseRxCAN(CAN_RxHeaderTypeDef *rxHeader, uint8_t *rxBuf)
{
    if(rxHeader->StdId == 0x205)
    {
        gm6020.id = rxHeader->StdId;
        gm6020.angle = (int16_t)((rxBuf[0] << 8) | rxBuf[1]);
        gm6020.speed = (int16_t)((rxBuf[2] << 8) | rxBuf[3]);
        gm6020.current = (int16_t)((rxBuf[4] << 8) | rxBuf[5]);
        gm6020.temperature = rxBuf[6];
    }
}

// ==========================================================
// ⭐⭐⭐ 核心补充：HAL库的CAN接收中断回调函数 ⭐⭐⭐
// 必须把这个函数写在 .cpp 文件的最后面！名字绝对不能写错！
// ==========================================================
void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
    CAN_RxHeaderTypeDef rxHeader;
    uint8_t rxData[8];

    // 从 FIFO0 读取报文
    if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &rxHeader, rxData) == HAL_OK)
    {
        // 调用刚才写的解析函数
        GM6020_ParseRxCAN(&rxHeader, rxData);
    }
}