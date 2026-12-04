#include "Bsp_Can.h"
#include "Bsp_LED.h"
#include "Bsp_Modbus.h"
#include "FreeRTOS.h"
#include "app.h"
#include "can.h"
#include "queue.h"
#include "stdbool.h"
#include "task.h"

volatile uint32_t g_can_tx_fail_count;
volatile uint32_t g_can_cmd_execute_count;
static volatile uint32_t g_can_lost_cnt;
extern volatile uint16_t g_modbus_period;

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

    HAL_CAN_ConfigFilter(&hcan, &filter);

    HAL_CAN_Start(&hcan);

    HAL_CAN_ActivateNotification(&hcan, CAN_IT_RX_FIFO0_MSG_PENDING);
}

void Bsp_Can_Send(uint8_t *data, uint32_t stdid, uint8_t dlc)
{
    CAN_TxHeaderTypeDef header = {0};
    header.DLC = dlc;
    header.ExtId = 0x00;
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

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
    Can_Rx_t Rx;
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    if (hcan->Instance == CAN1)
    {
        if (HAL_CAN_GetRxFifoFillLevel(hcan, CAN_RX_FIFO0) != 0)
        {
            if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &Rx.header, Rx.data) == HAL_OK)
            {
                if (xQueueSendFromISR(g_can_queue, &Rx, &xHigherPriorityTaskWoken) != pdPASS)
                {
                    g_can_tx_fail_count++;
                    portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
                }
                portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
            }
        }
    }
}

void HeartBeat_Pack(uint8_t data[8], heartbeat_state_t state, uint32_t uptime_ms)
{
    static uint16_t seq = 0;
    data[0] = 0x01;  //	心跳帧头
    data[1] = state; //	节点状态
    data[2] = (uint8_t)seq;

    data[3] = (uint8_t)(seq >> 8);
    seq++;

    data[4] = (uint8_t)uptime_ms;
    data[5] = (uint8_t)(uptime_ms >> 8);
    data[6] = (uint8_t)(uptime_ms >> 16);
    data[7] = (uint8_t)(uptime_ms >> 24);
}

void Temp_Humi_Pack(uint8_t data[8], uint16_t cmd_seq, uint16_t sample_seq, Kth2rMeasurement_t measurement)
{
    data[0] = (uint8_t)sample_seq; //	心跳帧头
    data[1] = (uint8_t)(sample_seq >> 8);

    data[2] = (uint8_t)measurement.humidity_dRH;
    data[3] = (uint8_t)(measurement.humidity_dRH >> 8);

    data[4] = (uint8_t)measurement.temperature_dC;
    data[5] = (uint8_t)(measurement.temperature_dC >> 8);

    data[6] = 0;
    data[7] = 0;
}

void Ack_Pack(uint8_t *data, uint8_t cmd, uint16_t cmd_seq, uint16_t value, uint8_t result)
{
    data[0] = cmd;
    data[1] = (uint8_t)cmd_seq;
    data[2] = (uint8_t)(cmd_seq >> 8);

    data[3] = 0x00;
    data[4] = 0x00;

    data[5] = value;
    data[6] = (uint8_t)(value >> 8);

    data[7] = result;
}

bool On_Cmd(uint8_t *data, Gatway_Cmd_t *cmd, last_can_cmd_t *last_cmd)
{
    cmd->cmd = data[0];
    cmd->cmd_seq = ((uint16_t)data[1]) | ((uint16_t)data[2] << 8);
    cmd->value = ((uint16_t)data[6]) | ((uint16_t)data[7] << 8);

    if (data[3] != 0 || data[4] != 0 || data[5] != 0) // 本协议要求命令保留字节为零
    {
        return false;
    }
    if (last_cmd->valid && last_cmd->cmd_seq == cmd->cmd_seq) // 上一条命令执行成功并且当前命令与上一条命令seq相同
    {
        return last_cmd->cmd == cmd->cmd && last_cmd->value == cmd->value;
        // 如果命令完全相同，直接返回true但是不重复执行，依旧返回ack
        // 如果如果操作码或者值不同，那应该是出错了，直接返回false，拒绝
    }
    if (cmd->cmd == CAN_CMD_SET_LED)
    {
        if (cmd->value == 0x01)
        {
            LED_ON();
            g_can_cmd_execute_count++;
        }
        else if (cmd->value == 0x00)
        {
            LED_OFF();
            g_can_cmd_execute_count++;
        }
        else
        {
            return false;
        }
        last_cmd->cmd = cmd->cmd;
        last_cmd->cmd_seq = cmd->cmd_seq;
        last_cmd->value = cmd->value;
        last_cmd->valid = true;
        return true;
    }
    else if (cmd->cmd == CAN_CMD_GET_NODE_INFO)
    {
        if (cmd->value != 0)
        {
            return false;
        }
        last_cmd->cmd = cmd->cmd;
        last_cmd->cmd_seq = cmd->cmd_seq;
        last_cmd->value = 0;
        last_cmd->valid = true;
        return true;
    }
    else if (cmd->cmd == CAN_CMD_SET_SAMPLE_PERIOD)
    {
        if (cmd->value < 1000 || cmd->value > 3000)
        {
            return false;
        }
        g_modbus_period = cmd->value;
        last_cmd->cmd = cmd->cmd;
        last_cmd->cmd_seq = cmd->cmd_seq;
        last_cmd->value = cmd->value;
        last_cmd->valid = true;
        return true;
    }

    return false;
}
