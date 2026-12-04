#include "bsp_can.h"
#include "FreeRTOS.h"
#include "bsp_uart1.h"
#include "can.h"
#include "cmsis_os2.h"
#include "main.h"
#include "stdio.h"
#include "task.h"
#include <stdbool.h>

osMessageQueueId_t can_rx_q;
volatile can_tx_t g_can_tx;
volatile uint32_t g_tx_mailbox;

uint8_t Bsp_Can_Init(void)
{
    can_rx_q = osMessageQueueNew(8, sizeof(Msg_Rx_t), NULL);
    if (can_rx_q == NULL)
    {
        return 0;
    }
    CAN_FilterTypeDef filter = {0};
    filter.FilterBank = 0;
    filter.FilterFIFOAssignment = CAN_FILTER_FIFO0;
    filter.FilterIdHigh = 0x0000;
    filter.FilterIdLow = 0x0000;
    filter.FilterMaskIdHigh = 0x0000;
    filter.FilterMaskIdLow = 0x0000;
    filter.FilterMode = CAN_FILTERMODE_IDMASK;
    filter.FilterScale = CAN_FILTERSCALE_32BIT;
    filter.SlaveStartFilterBank = 14; // 仅在双 CAN 设备中生效，用于划分主 CAN（CAN1）和从 CAN（CAN2）使用的筛选器组范围。
    filter.FilterActivation = CAN_FILTER_ENABLE;

    if (HAL_CAN_ConfigFilter(&hcan1, &filter) != HAL_OK)
    {
        return 0;
    }

    if (HAL_CAN_Start(&hcan1) != HAL_OK)
    {
        return 0;
    }

    if (HAL_CAN_ActivateNotification(&hcan1, CAN_IT_RX_FIFO0_MSG_PENDING) != HAL_OK)
    {
        return 0;
    }
    if (HAL_CAN_ActivateNotification(&hcan1, CAN_IT_TX_MAILBOX_EMPTY) != HAL_OK)
    {
        return 0;
    }
    return 1;
}

CAN_TxHeaderTypeDef Build_Can_Std_Header(uint32_t StdID)
{
    CAN_TxHeaderTypeDef header = {0};
    header.StdId = StdID;
    header.ExtId = 0;
    header.IDE = CAN_ID_STD;
    header.RTR = CAN_RTR_DATA;
    header.DLC = 8;
    header.TransmitGlobalTime = DISABLE;
    return header;
}
bool Bsp_Can_Send(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *pHeader,
                  uint8_t *data, uint32_t *pTxMailbox)
{
    taskENTER_CRITICAL();
    g_can_tx.is_tx_done = 0;
    HAL_StatusTypeDef status = HAL_CAN_AddTxMessage(hcan, pHeader, data, pTxMailbox);
    if (status == HAL_OK)
    {
        g_tx_mailbox = *pTxMailbox;
        taskEXIT_CRITICAL();
        return true;
    }
    taskEXIT_CRITICAL();
    Printf("can message send fail");
    return false;
}

uint8_t Bsp_Can_Recieve_Std(CAN_HandleTypeDef *hcan, CAN_RxHeaderTypeDef *pHeader, uint8_t *data)
{
    if (pHeader == NULL || data == NULL)
    {
        return 0U;
    }
    if (HAL_CAN_GetRxFifoFillLevel(hcan, CAN_RX_FIFO0) != 0)
    {
        if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, pHeader, data) != HAL_OK)
        {
            return 0;
        }
        return 1;
    }
    return 0;
}

void HAL_CAN_RxFifo0MsgPendingCallback(CAN_HandleTypeDef *hcan)
{
    Msg_Rx_t msg_rx;
    static volatile uint32_t can_rx_queue_drop_count;
    if (hcan == &hcan1)
    {
        if (HAL_CAN_GetRxFifoFillLevel(hcan, CAN_RX_FIFO0) != 0)
        {
            if (HAL_CAN_GetRxMessage(hcan, CAN_RX_FIFO0, &msg_rx.header, msg_rx.data) != HAL_OK)
            {
                return;
            }
            if (osMessageQueuePut(can_rx_q, &msg_rx, 0, 0) != osOK)
            {
                can_rx_queue_drop_count++;
                return;
            }
        }
    }
}
void HAL_CAN_TxMailbox0CompleteCallback(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1)
    {
        if (g_tx_mailbox == CAN_TX_MAILBOX0)
        {
            g_can_tx.is_tx_done = 1;
            g_can_tx.tx_done_at = HAL_GetTick();
        }
    }
}
void HAL_CAN_TxMailbox1CompleteCallback(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1)
    {
        if (g_tx_mailbox == CAN_TX_MAILBOX1)
        {
            g_can_tx.is_tx_done = 1;
            g_can_tx.tx_done_at = HAL_GetTick();
        }
    }
}
void HAL_CAN_TxMailbox2CompleteCallback(CAN_HandleTypeDef *hcan)
{
    if (hcan == &hcan1)
    {
        if (g_tx_mailbox == CAN_TX_MAILBOX2)
        {
            g_can_tx.is_tx_done = 1;
            g_can_tx.tx_done_at = HAL_GetTick();
        }
    }
}

void Can_Get_Tx_Done(can_tx_t *can_tx)
{
    taskENTER_CRITICAL();
    can_tx->is_tx_done = g_can_tx.is_tx_done;
    can_tx->tx_done_at = g_can_tx.tx_done_at;
    if (can_tx->is_tx_done == 1)
    {
        g_can_tx.is_tx_done = 0;
    }
    taskEXIT_CRITICAL();
}
