#include "app.h"
#include "Bsp_Can.h"
#include "Bsp_LED.h"
#include "Bsp_Modbus.h"
#include "Bsp_Uart1.h"
#include "FreeRTOS.h"
#include "main.h"
#include "queue.h"
#include "semphr.h"
#include "stream_buffer.h"
#include "task.h"
#include "usart.h"
#include <string.h>

volatile uint32_t g_heartbeat = 0;
volatile uint32_t g_error_code = 0;
volatile uint8_t g_uart1_busy = 0;
volatile uint16_t g_modbus_period = 3000U;

QueueHandle_t g_can_queue;
QueueHandle_t g_log_queue;

SemaphoreHandle_t g_log_semap;

static last_can_cmd_t last_cmd;

extern volatile uint32_t g_can_cmd_execute_count;

/* 所有 ACK 的唯一出口 */
static void Send_Ack(uint8_t *data)
{
    Bsp_Can_Send(data, ACK_CAN_ID, 8U);
}

void App_Init(void)
{
    g_can_queue = xQueueCreate(10, sizeof(Can_Rx_t));
    if (g_can_queue == NULL)
    {
        App_Error_Handler(4U); // 队列创建失败
    }

    g_log_queue = xQueueCreate(10, sizeof(PrintMsg_t));
    if (g_log_queue == NULL)
    {
        App_Error_Handler(4U); // 队列创建失败
    }

    g_log_semap = xSemaphoreCreateBinary();
    if (g_log_semap == NULL)
    {
        App_Error_Handler(5U); // 信号量创建失败
    }
    xSemaphoreGive(g_log_semap);
    Bsp_LED_Init();
    Bsp_Can_Init();
    Bsp_Modbus_Init();
}

void Can_Task(void *arg)
{
    Can_Rx_t Rx;
    Gatway_Cmd_t cmd;
    uint8_t data[8] = {0};
    while (1)
    {
        vTaskDelay(10);
        for (uint8_t i = 0; i < 3; i++)
        {
            if (xQueueReceive(g_can_queue, &Rx, portMAX_DELAY) == pdPASS)
            {
                if (Rx.header.IDE != CAN_ID_STD ||
                    Rx.header.RTR != CAN_RTR_DATA ||
                    Rx.header.DLC != 8 ||
                    Rx.header.StdId != 0x01)
                {
                    continue;
                }

                bool executed = On_Cmd(Rx.data, &cmd, &last_cmd);

                if (executed)
                {
                    uint8_t data[8];
                    if (cmd.cmd == CAN_CMD_SET_LED)
                    {
                        Ack_Pack(data, cmd.cmd, cmd.cmd_seq, cmd.value, 0x01);
                        Send_Ack(data);
                    }
                    else if (cmd.cmd == CAN_CMD_GET_NODE_INFO)
                    {
                        Ack_Pack(data, cmd.cmd, cmd.cmd_seq, g_modbus_period, 0x01);
                        Send_Ack(data);
                    }
                    else if (cmd.cmd == CAN_CMD_SET_SAMPLE_PERIOD)
                    {

                        Ack_Pack(data, cmd.cmd, cmd.cmd_seq, cmd.value, 0x01);
                        Send_Ack(data);
                    }
                    Printf("send ack\r\n");
                }
                else
                {
                    Ack_Pack(data, cmd.cmd, cmd.cmd_seq, cmd.value, 0xFF);
                    Send_Ack(data);
                }
            }
            else
            {
                break;
            }
        }
    }
}

void HeartBeat_Task(void *arg)
{
    uint8_t data[8] = {0};
    TickType_t last_wake = xTaskGetTickCount();
    while (1)
    {
        xTaskDelayUntil(&last_wake, pdMS_TO_TICKS(500));

        Bsp_Can_Send(data, HEARTBEAT_CAN_ID, 1U);

        Printf("send heartbeat\r\n");
    }
}

void Log_Task(void *arg)
{
    static PrintMsg_t Msg;
    while (1)
    {
        vTaskDelay(10);
        if (xSemaphoreTake(g_log_semap, portMAX_DELAY) == pdPASS)
        {
            if (xQueueReceive(g_log_queue, &Msg, portMAX_DELAY) == pdPASS)
            {

                if (HAL_UART_Transmit_IT(&huart1, (const uint8_t *)Msg.data, strlen(Msg.data)) != HAL_OK)
                {
                    xSemaphoreGive(g_log_semap);
                }
            }
        }
    }
}
void Modbus_Task(void *arg)
{
    uint8_t data[16] = {0};
    static uint8_t len = 0;
    static uint16_t sample_seq = 0;
    uint32_t last_modbus_readregister_ms = HAL_GetTick();
    static uint8_t waiting_response;
    static uint32_t request_started_ms;
    static sensor_sample_t sensor_sample;
    while (1)
    {
        uint8_t temp_flag = Modbus_Get_Restore_Flag();
        if (temp_flag == 1)
        {
            waiting_response = 0;
            len = 0;
            if (Modbus_Restore_Uart_Rx())
            {
                Printf("Modbus restore success\r\n");
            }
            else
            {
                vTaskDelay(20);
                continue;
            }
        }

        uint32_t now_ms = HAL_GetTick();
        if (now_ms - last_modbus_readregister_ms >= g_modbus_period)
        {
            last_modbus_readregister_ms = now_ms;
            len = 0;
            if (ModbusRtu_ReadHoldingRegisters(0x01, 0x0300, 2) != MODBUS_OK)
            {
                Printf("modbus send failed\r\n");
                continue;
            }
            waiting_response = 1;
            request_started_ms = HAL_GetTick();
        }

        TickType_t wait = (len == 0)
                              ? pdMS_TO_TICKS(10)
                              : pdMS_TO_TICKS(50);
        if (HAL_GetTick() - request_started_ms >= 500 && waiting_response == 1)
        {
            waiting_response = 0;
            len = 0;
            Printf("modbus response timeout\r\n");
        }
        if (len >= sizeof(data))
        {
            len = 0;
            waiting_response = 0;
        }
        if (xStreamBufferReceive(g_modbus_rx_buf, &data[len], 1, wait) == pdPASS)
        {
            if (waiting_response == 0)
            {
                len = 0;
                continue;
            }
            len++;
        }
        else
        {

            len = 0;
        }
        if (len == 5 && data[1] == 0x83)
        {
            uint16_t crc = Modbus_Crc16(data, 3);
            if (crc != ((uint16_t)data[3] | ((uint16_t)data[4] << 8)))
            {
                Printf("modbus exception crc fail\r\n");
            }
            else if (data[0] != 0x01)
            {
                Printf("modbus unexpected slave\r\n");
            }
            else
            {
                Printf("modbus expection code=0x%02x\r\n", (unsigned)data[2]);
            }
            waiting_response = 0;
            len = 0;
            continue;
        }
        if (len == 9)
        {
            uint16_t crc = Modbus_Crc16(data, 7);
            if (crc == ((uint16_t)data[7] | ((uint16_t)data[8] << 8)))
            {
                if (data[0] == 0x01 && data[1] == 0x03 && data[2] == 0x04)
                {
                    sensor_sample.measurement.temperature_dC = ((uint16_t)data[3] << 8) | ((uint16_t)data[4]);
                    sensor_sample.measurement.humidity_dRH = ((uint16_t)data[5] << 8) | ((uint16_t)data[6]);
                    if (sensor_sample.measurement.humidity_dRH <= 1000)
                    {
                        sensor_sample.sample_seq = sample_seq++;
                        sensor_sample.sampled_at_ms = HAL_GetTick();
                        /* 采集完成即刻发送，不再等心跳节拍，避免发送时刻被 500 ms 量化 */
                        uint8_t payload[8];
                        Temp_Humi_Pack(payload, 0U, sensor_sample.sample_seq, sensor_sample.measurement);
                        Bsp_Can_Send(payload, TEMP_HUMI_CAN_ID, 8U);
                        Printf("temp = %d.%dC humi = %d.%d%%\r\n", sensor_sample.measurement.temperature_dC / 10,
                               sensor_sample.measurement.temperature_dC % 10,
                               sensor_sample.measurement.humidity_dRH / 10,
                               sensor_sample.measurement.humidity_dRH % 10);
                    }
                    else
                    {
                        Printf("humidity out of range\r\n");
                    }
                }
                else
                {
                    Printf("modbus response header mismatch\r\n");
                }
            }
            else
            {
                Printf("modbus response crc fail\r\n");
            }
            waiting_response = 0;
            len = 0;
        }
    }
}

void App_Start(void) // 由main调用
{

    if (xTaskCreate(Can_Task, "can_task", 512, NULL, 2, NULL) != pdPASS)
    {
        App_Error_Handler(3U); // 错误码3：任务创建失败
    }

    if (xTaskCreate(HeartBeat_Task, "heartbeat_task", 256, NULL, 2, NULL) != pdPASS)
    {
        App_Error_Handler(3U); // 错误码3：任务创建失败
    }

    if (xTaskCreate(Log_Task, "log_task", 256, NULL, 3, NULL) != pdPASS)
    {
        App_Error_Handler(3U); // 错误码3：任务创建失败
    }
    if (xTaskCreate(Modbus_Task, "modbus_task", 512, NULL, 2, NULL) != pdPASS)
    {
        App_Error_Handler(3U); // 错误码3：任务创建失败
    }
    vTaskStartScheduler(); // 启动调度器，正常运行后不会返回
    App_Error_Handler(4U); // 错误码4：调度器启动失败后返回
}

void App_Error_Handler(uint32_t code)
{
    g_error_code = code;
    __disable_irq();
    for (;;)
    {
        __NOP();
    }
}

void vApplicationStackOverflowHook(TaskHandle_t xTask, char *pcTaskName) // 内核规定的回调签名
{                                                                        // 开始故障处理
    App_Error_Handler(2U);                                               // 本项目约定错误码2表示检测到任务栈溢出
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *huart)
{
    BaseType_t xHigherPriorityTaskWoken = pdFALSE;
    if (huart->Instance == USART1)
    {
        xSemaphoreGiveFromISR(g_log_semap, &xHigherPriorityTaskWoken);
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
    if (huart->Instance == USART2)
    {
        Set_Modbus_Mode(MODBUS_RX_MODE);
        xSemaphoreGiveFromISR(g_modbus_send_s, &xHigherPriorityTaskWoken);
        portYIELD_FROM_ISR(xHigherPriorityTaskWoken);
    }
}
