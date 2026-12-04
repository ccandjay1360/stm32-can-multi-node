#include "Bsp_Can.h"
#include "app.h"
#include "can.h"
#include "queue.h"
#include "task.h"

volatile uint32_t g_can_tx_fail_count;

void Bsp_Can_Init(void)
{
    CAN_FilterTypeDef filter = {0};

    filter.FilterBank = 0;
    filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
    filter.FilterIdHigh = 0x0000;
    filter.FilterIdLow = 0x0000;
    filter.FilterMaskIdHigh = 0x0000;
    filter.FilterMaskIdLow = 0x0000;
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;
    filter.SlaveStartFilterBank = 14;
    filter.FilterActivation = CAN_FILTER_ENABLE;

    /* 过滤器必须在 Start 之前配置，否则接收不到任何帧 */
    if (HAL_CAN_ConfigFilter(&hcan, &filter) != HAL_OK)
    {
        Error_Handler();
    }
    if (HAL_CAN_Start(&hcan) != HAL_OK)
    {
        Error_Handler();
    }

    /* 优先级数值必须 >= configMAX_SYSCALL_INTERRUPT_PRIORITY(5)，否则 FromISR 不安全 */
    HAL_NVIC_SetPriority(USB_LP_CAN1_RX0_IRQn, 5, 0);
    HAL_NVIC_EnableIRQ(USB_LP_CAN1_RX0_IRQn);

    if (HAL_CAN_ActivateNotification(&hcan, CAN_IT_RX_FIFO0_MSG_PENDING) != HAL_OK)
    {
        Error_Handler();
    }
}

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan_ptr)
{
    Can_Rx_t frame;
    BaseType_t woken = pdFALSE;

    if (HAL_CAN_GetRxMessage(hcan_ptr, CAN_RX_FIFO0, &frame.header, frame.data) != HAL_OK)
    {
        return;
    }

    (void)xQueueSendFromISR(g_can_cmd_queue, &frame, &woken);
    portYIELD_FROM_ISR(woken);
}

void Ack_Pack(uint8_t *data, uint8_t cmd, uint16_t seq, uint16_t value, uint8_t result)
{
    data[0] = cmd;
    data[1] = (uint8_t)seq;
    data[2] = (uint8_t)(seq >> 8);
    data[3] = 0U;
    data[4] = 0U;
    data[5] = (uint8_t)value;
    data[6] = (uint8_t)(value >> 8);
    data[7] = result;
}

bool On_Cmd(uint8_t *data, imu_cmd_t *cmd, last_cmd_t *last_cmd)
{
    cmd->cmd = data[0];
    cmd->cmd_seq = ((uint16_t)data[1]) | ((uint16_t)data[2] << 8);
    cmd->value = ((uint16_t)data[6]) | ((uint16_t)data[7] << 8);

    if (data[3] != 0U || data[4] != 0U || data[5] != 0U) /* 保留字节必须为零 */
    {
        return false;
    }
    if (last_cmd->valid && last_cmd->cmd_seq == cmd->cmd_seq) /* 上一条执行成功且序号相同 */
    {
        /* 完全相同的重发：回 ACK 但不重复执行；同序号不同参数：判为异常，拒绝 */
        return last_cmd->cmd == cmd->cmd && last_cmd->value == cmd->value;
    }
    if (cmd->cmd == CAN_CMD_GET_NODE_INFO)
    {
        if (cmd->value != 0U)
        {
            return false;
        }
        last_cmd->cmd = cmd->cmd;
        last_cmd->cmd_seq = cmd->cmd_seq;
        last_cmd->value = 0U;
        last_cmd->valid = true;
        return true;
    }
    if (cmd->cmd == CAN_CMD_SET_SAMPLE_PERIOD)
    {
        if (cmd->value < IMU_PERIOD_MIN_MS || cmd->value > IMU_PERIOD_MAX_MS)
        {
            return false;
        }
        g_collect_period_ms = cmd->value;
        last_cmd->cmd = cmd->cmd;
        last_cmd->cmd_seq = cmd->cmd_seq;
        last_cmd->value = cmd->value; /* 必须记录新值，否则重发会被判成"同序号不同参数" */
        last_cmd->valid = true;
        return true;
    }
    return false;
}

void Bsp_Can_Send(uint8_t *data, uint32_t stdid, uint8_t dlc)
{
    CAN_TxHeaderTypeDef header = {0};
    header.DLC = dlc;
    header.IDE = CAN_ID_STD;
    header.RTR = CAN_RTR_DATA;
    header.StdId = stdid;

    uint32_t mailbox;
    taskENTER_CRITICAL();
    if (HAL_CAN_AddTxMessage(&hcan, &header, data, &mailbox) != HAL_OK)
    {
        g_can_tx_fail_count++;
    }
    taskEXIT_CRITICAL();
}
