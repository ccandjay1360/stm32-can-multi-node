#include "app.h"
#include "Bsp_Can.h"
#include "Bsp_Uart1.h"
#include "i2c.h"
#include "semphr.h"
#include "task.h"
#include "usart.h"
#include <stdbool.h>
#include <string.h>

typedef struct
{
    uint8_t accel[8];
    uint8_t gyro[8];
    bool valid;
} imu_report_t;

volatile uint32_t g_error_code;
volatile uint16_t g_collect_period_ms = 500U;   /* 默认 500 ms，命令 0x10 可改 */
QueueHandle_t g_log_queue;
QueueHandle_t g_can_cmd_queue;
static SemaphoreHandle_t g_log_semap;
static uint8_t g_accel_send_data[8];
static uint8_t g_gyro_send_data[8];
static uint16_t g_sample_seq = 0;
static QueueHandle_t g_report_queue;
static imu_report_t g_imu_report;
void App_Init(void)
{
    g_report_queue = xQueueCreate(1U, sizeof(imu_report_t));
    if (g_report_queue == NULL)
    {
        App_Error_Handler(4U);
    }
    g_log_queue = xQueueCreate(10U, sizeof(PrintMsg_t));
    if (g_log_queue == NULL)
    {
        App_Error_Handler(4U);
    }
    /* 队列必须在 Bsp_Can_Init 之前建好：中断一旦使能就可能立即写入 */
    g_can_cmd_queue = xQueueCreate(4U, sizeof(Can_Rx_t));
    if (g_can_cmd_queue == NULL)
    {
        App_Error_Handler(4U);
    }
    g_log_semap = xSemaphoreCreateBinary();
    if (g_log_semap == NULL)
    {
        App_Error_Handler(5U);
    }
    xSemaphoreGive(g_log_semap);
    Bsp_Can_Init();
}

static void Log_Imu_Zero_Sample(const uint8_t data[14])
{
    Printf("[IMU-DIAG] RAW %02X %02X %02X %02X %02X %02X %02X "
           "%02X %02X %02X %02X %02X %02X %02X\r\n",
           (unsigned)data[0], (unsigned)data[1], (unsigned)data[2], (unsigned)data[3],
           (unsigned)data[4], (unsigned)data[5], (unsigned)data[6], (unsigned)data[7],
           (unsigned)data[8], (unsigned)data[9], (unsigned)data[10], (unsigned)data[11],
           (unsigned)data[12], (unsigned)data[13]);

    const uint8_t registers[] = {0x6BU, 0x6CU, 0x3AU, 0x3BU, 0x3DU, 0x3FU};
    for (size_t index = 0; index < sizeof(registers); index++)
    {
        uint8_t value = 0U;
        HAL_StatusTypeDef status = HAL_I2C_Mem_Read(&hi2c2, 0x68U << 1, registers[index],
                                                   I2C_MEMADD_SIZE_8BIT, &value, 1U, 50U);
        Printf("[IMU-DIAG] reg 0x%02X = 0x%02X HAL=%u\r\n",
               (unsigned)registers[index], (unsigned)value, (unsigned)status);
    }
}

static void Collect_Task(void *arg)
{
    vTaskDelay(200);
    uint8_t who = 0U;
    HAL_StatusTypeDef result = HAL_I2C_Mem_Read(&hi2c2, 0x68U << 1, 0x75U, I2C_MEMADD_SIZE_8BIT, &who, 1U, 50U);
    if (result == HAL_OK)
    {
        Printf("MPU6050 WHO_AM_I = 0x%02X\r\n", (unsigned)who);
        if (who == 0x68U)
        {
            uint8_t power = 0x00U;
            HAL_StatusTypeDef wake_result = HAL_I2C_Mem_Write(
                &hi2c2, 0x68U << 1, 0x6BU, I2C_MEMADD_SIZE_8BIT,
                &power, 1U, 50U);

            uint8_t readback = 0U;
            if (wake_result == HAL_OK &&
                HAL_I2C_Mem_Read(&hi2c2, 0x68U << 1, 0x6BU, I2C_MEMADD_SIZE_8BIT,
                                 &readback, 1U, 50U) == HAL_OK)
            {
                Printf("MPU6050 PWR_MGMT_1 = 0x%02X\r\n", (unsigned)readback);
            }
            else
            {
                Printf("MPU6050 wake write/read failed\r\n");
            }
        }
    }
    else
    {
        Printf("MPU6050 I2C read failed: %u\r\n", (unsigned)result);
    }
    uint32_t last_read_mpu6050 = HAL_GetTick();
    static uint8_t mpu6050_data[14] = {0};
    bool zero_sample_logged = false;

    TickType_t last_collect = xTaskGetTickCount();

    while (1)
    {

        xTaskDelayUntil(&last_collect, pdMS_TO_TICKS(g_collect_period_ms));

        if (HAL_I2C_Mem_Read(&hi2c2, 0x68U << 1, 0x3BU, I2C_MEMADD_SIZE_8BIT, mpu6050_data, sizeof(mpu6050_data), 50U) == HAL_OK)
        {
            int16_t ax = ((int16_t)mpu6050_data[0] << 8) | (int16_t)mpu6050_data[1];
            int16_t ay = ((int16_t)mpu6050_data[2] << 8) | (int16_t)mpu6050_data[3];
            int16_t az = ((int16_t)mpu6050_data[4] << 8) | (int16_t)mpu6050_data[5];

            int16_t gx = ((int16_t)mpu6050_data[8] << 8) | (int16_t)mpu6050_data[9];
            int16_t gy = ((int16_t)mpu6050_data[10] << 8) | (int16_t)mpu6050_data[11];
            int16_t gz = ((int16_t)mpu6050_data[12] << 8) | (int16_t)mpu6050_data[13];

            if (!zero_sample_logged && ax == 0 && ay == 0 && az == 0 && gx == 0 && gy == 0 && gz == 0)
            {
                zero_sample_logged = true;
                Log_Imu_Zero_Sample(mpu6050_data);
            }

            /* 每 10 个样本打印一次，避免日志被采样行淹没；周期越快打印越密 */
            if ((g_sample_seq % 10U) == 0U)
            {
                Printf("SEQ=%u A=%d,%d,%d G=%d,%d,%d\r\n",
                       (unsigned)g_sample_seq, (int)ax, (int)ay, (int)az,
                       (int)gx, (int)gy, (int)gz);
            }
            taskENTER_CRITICAL();
            g_imu_report.accel[0] = g_sample_seq;
            g_imu_report.accel[1] = g_sample_seq >> 8;
            g_imu_report.accel[2] = ax;
            g_imu_report.accel[3] = ax >> 8;
            g_imu_report.accel[4] = ay;
            g_imu_report.accel[5] = ay >> 8;
            g_imu_report.accel[6] = az;
            g_imu_report.accel[7] = az >> 8;

            g_imu_report.gyro[0] = g_sample_seq;
            g_imu_report.gyro[1] = g_sample_seq >> 8;
            g_imu_report.gyro[2] = gx;
            g_imu_report.gyro[3] = gx >> 8;
            g_imu_report.gyro[4] = gy;
            g_imu_report.gyro[5] = gy >> 8;
            g_imu_report.gyro[6] = gz;
            g_imu_report.gyro[7] = gz >> 8;

            g_imu_report.valid = true;
            taskEXIT_CRITICAL();

            if (xQueueOverwrite(g_report_queue, &g_imu_report) == pdPASS)
            {
                g_sample_seq++;
            }
        }
        else
        {
            taskENTER_CRITICAL();
            g_imu_report.valid = false;
            taskEXIT_CRITICAL();
            (void)xQueueOverwrite(g_report_queue, &g_imu_report);
        }
    }
}

static void Report_Task(void *arg)
{
    (void)arg;
    uint8_t data[8] = {0x01U};
    static imu_report_t rx_report;
    TickType_t last_report = xTaskGetTickCount();

    while (1)
    {
        xTaskDelayUntil(&last_report, pdMS_TO_TICKS(500));

        bool received = (xQueueReceive(g_report_queue, &rx_report, 0U) == pdPASS);

        if (received)
        {
            data[0] = rx_report.valid ? 0x00U : 0x01U;
        }

        Bsp_Can_Send(data, HEARTBEAT_CAN_ID, 1U);

        if (received && rx_report.valid)
        {
            Bsp_Can_Send(rx_report.accel, MPU6050_ACCEL_CAN_ID, 8U);
            Bsp_Can_Send(rx_report.gyro, MPU6050_GYRO_CAN_ID, 8U);
        }
    }
}

static void Log_Task(void *arg)
{
    (void)arg;
    static PrintMsg_t message;
    while (1)
    {
        if (xSemaphoreTake(g_log_semap, portMAX_DELAY) == pdPASS &&
            xQueueReceive(g_log_queue, &message, portMAX_DELAY) == pdPASS)
        {
            if (HAL_UART_Transmit_IT(&huart1, (const uint8_t *)message.data,
                                     (uint16_t)strlen(message.data)) != HAL_OK)
            {
                xSemaphoreGive(g_log_semap);
            }
        }
    }
}

static void Cmd_Task(void *arg)
{
    (void)arg;
    static Can_Rx_t rx;
    static imu_cmd_t cmd;
    static last_cmd_t last_cmd;
    uint8_t ack[8];

    while (1)
    {
        if (xQueueReceive(g_can_cmd_queue, &rx, portMAX_DELAY) != pdPASS)
        {
            continue;
        }
        /* 过滤器为全通，必须自行剔除心跳(0x101/0x102)与样本帧(0x201/0x302/0x402) */
        if (rx.header.IDE != CAN_ID_STD || rx.header.RTR != CAN_RTR_DATA ||
            rx.header.DLC != 8U || rx.header.StdId != CMD_CAN_ID)
        {
            continue;
        }

        if (On_Cmd(rx.data, &cmd, &last_cmd))
        {
            if (cmd.cmd == CAN_CMD_GET_NODE_INFO)
            {
                Ack_Pack(ack, cmd.cmd, cmd.cmd_seq, g_collect_period_ms, 0x01U);
                Printf("[CMD] query seq=%u -> period=%u\r\n",
                       (unsigned)cmd.cmd_seq, (unsigned)g_collect_period_ms);
            }
            else
            {
                Ack_Pack(ack, cmd.cmd, cmd.cmd_seq, cmd.value, 0x01U);
                Printf("[CMD] set seq=%u period=%u\r\n",
                       (unsigned)cmd.cmd_seq, (unsigned)cmd.value);
            }
        }
        else
        {
            Ack_Pack(ack, cmd.cmd, cmd.cmd_seq, cmd.value, 0xFFU);
            Printf("[CMD] reject op=%02X seq=%u val=%u\r\n",
                   (unsigned)cmd.cmd, (unsigned)cmd.cmd_seq, (unsigned)cmd.value);
        }
        Bsp_Can_Send(ack, ACK_CAN_ID, 8U);
    }
}

void App_Start(void)
{
    if (xTaskCreate(Report_Task, "Report_Task", 512U, NULL, 2U, NULL) != pdPASS ||
        xTaskCreate(Log_Task, "log_task", 256U, NULL, 3U, NULL) != pdPASS ||
        xTaskCreate(Collect_Task, "Collect_Task", 512U, NULL, 2U, NULL) != pdPASS ||
        xTaskCreate(Cmd_Task, "cmd_task", 256U, NULL, 2U, NULL) != pdPASS)
    {
        App_Error_Handler(3U);
    }
    vTaskStartScheduler();
    App_Error_Handler(4U);
}

void App_Error_Handler(uint32_t code)
{
    g_error_code = code;
    Error_Handler();
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    App_Error_Handler(2U);
}

void HAL_UART_TxCpltCallback(UART_HandleTypeDef *uart)
{
    if (uart->Instance == USART1)
    {
        BaseType_t task_woken = pdFALSE;
        xSemaphoreGiveFromISR(g_log_semap, &task_woken);
        portYIELD_FROM_ISR(task_woken);
    }
}
