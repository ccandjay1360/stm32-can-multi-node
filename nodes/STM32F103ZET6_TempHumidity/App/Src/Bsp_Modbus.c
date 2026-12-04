#include "Bsp_Modbus.h"
#include "FreeRTOS.h"
#include "app.h"
#include "gpio.h"
#include "semphr.h"
#include "stream_buffer.h"
#include "task.h"
#include "usart.h"

SemaphoreHandle_t g_modbus_send_s;
StreamBufferHandle_t g_modbus_rx_buf;

static uint32_t g_modbus_send_lost;
static uint32_t g_modbus_rx_lost;
static uint32_t g_modbus_rx_restart_fail; /* 记录下一字节接收启动失败次数 */

static volatile uint8_t g_need_restore_rx;
static uint16_t g_uart2_error_cnt;
static uint16_t g_uart2_error_code;
static uint8_t rx_data;

uint16_t Modbus_Crc16(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFFU;

    for (uint16_t i = 0; i < length; i++)
    {
        crc ^= data[i];

        for (uint8_t bit = 0; bit < 8; bit++)
        {
            if ((crc & 1U) != 0U)
                crc = (crc >> 1) ^ 0xA001U;
            else
                crc >>= 1;
        }
    }

    return crc;
}

void Bsp_Modbus_Init(void)
{
    g_modbus_send_s = xSemaphoreCreateBinary();
    if (g_modbus_send_s == NULL)
    {
        App_Error_Handler(5U); // 信号量创建失败
    }
    xSemaphoreGive(g_modbus_send_s);
    g_modbus_rx_buf = xStreamBufferCreate(64, 1);
    if (g_modbus_rx_buf == NULL)
    {
        App_Error_Handler(6U); // 流缓冲区创建失败
    }
    if (HAL_UART_Receive_IT(&huart2, &rx_data, 1) != HAL_OK)
    {
        App_Error_Handler(6U); /* 初始化失败时停止，避免系统带着失效接收继续运行 */
    }
}

ModbusStatus_t ModbusRtu_ReadHoldingRegisters(
    uint8_t slave,
    uint16_t start_address,
    uint16_t register_count)
{
    static uint8_t data[8];
    data[0] = slave;
    data[1] = 0x03;
    data[2] = (uint8_t)(start_address >> 8);
    data[3] = (uint8_t)start_address;

    data[4] = (uint8_t)(register_count >> 8);
    data[5] = (uint8_t)register_count;

    uint16_t crc = Modbus_Crc16(data, 6);

    data[6] = (uint8_t)(crc);
    data[7] = (uint8_t)(crc >> 8);

    if (xSemaphoreTake(g_modbus_send_s, 100) == pdPASS)
    {
        Set_Modbus_Mode(MODBUS_TX_MODE);
        if (HAL_UART_Transmit_IT(&huart2, data, 8) != HAL_OK)
        {
            Set_Modbus_Mode(MODBUS_RX_MODE);
            xSemaphoreGive(g_modbus_send_s);
            g_modbus_send_lost++;
            return MODBUS_UART_ERROR;
        }
        return MODBUS_OK;
    }
    return MODBUS_UART_ERROR;
}

void HAL_UART_RxCpltCallback(UART_HandleTypeDef *huart)
{
    uint8_t temp_rx_data;
    BaseType_t pxHigherPriorityTaskWoken = pdFALSE;
    if (huart->Instance == USART2)
    {
        temp_rx_data = rx_data;
        if (HAL_UART_Receive_IT(&huart2, &rx_data, 1) != HAL_OK)
        {
            g_need_restore_rx = 1;
            g_modbus_rx_restart_fail++;
        }

        if (xStreamBufferSendFromISR(g_modbus_rx_buf, &temp_rx_data, 1, &pxHigherPriorityTaskWoken) != pdPASS)
        {
            g_modbus_rx_lost++;
        }
        portYIELD_FROM_ISR(pxHigherPriorityTaskWoken);
    }
}
void HAL_UART_ErrorCallback(UART_HandleTypeDef *huart)
{
    if (huart->Instance == USART2)
    {
        g_uart2_error_code = huart->ErrorCode;
        g_uart2_error_cnt++;
        g_need_restore_rx = 1;
    }
}
void Set_Modbus_Mode(uint8_t pin_set)
{
    HAL_GPIO_WritePin(RS485_RE_GPIO_Port, RS485_RE_Pin, pin_set ? GPIO_PIN_SET : GPIO_PIN_RESET);
}

bool Modbus_Restore_Uart_Rx(void)
{
    if (HAL_UART_AbortReceive_IT(&huart2) != HAL_OK)
    {
        g_need_restore_rx = 1;
        return false;
    }
    __HAL_UART_CLEAR_OREFLAG(&huart2);
    if (xStreamBufferReset(g_modbus_rx_buf) != pdPASS)
    {
        g_need_restore_rx = 1;
        Printf("stream buf reset fail\r\n");
        return false;
    }
    if (HAL_UART_Receive_IT(&huart2, &rx_data, 1) != HAL_OK)
    {
        g_need_restore_rx = 1;
        g_modbus_rx_restart_fail++;
        return false;
    }
    return true;
}
uint8_t Modbus_Get_Restore_Flag(void)
{
    portENTER_CRITICAL();
    uint8_t temp_flag = g_need_restore_rx;
    g_need_restore_rx = 0;
    portEXIT_CRITICAL();
    return temp_flag;
}
