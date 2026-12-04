#ifndef APP_APPLICATION_H
#define APP_APPLICATION_H

#include "main.h"
#include "FreeRTOS.h"
#include "queue.h"

extern volatile uint32_t g_error_code;
extern QueueHandle_t g_log_queue;
extern volatile uint16_t g_collect_period_ms;   /* MPU6050 采集周期，命令通道可改，仅 RAM 生效 */

void App_Init(void);
void App_Start(void);
void App_Error_Handler(uint32_t code);

#endif
