#ifndef APP_APPLICATION_H
#define APP_APPLICATION_H

#include "main.h"
#include <stdbool.h>
#include "FreeRTOS.h"
#include "queue.h"
#include "semphr.h"

extern volatile uint32_t g_error_code;
extern volatile uint8_t g_uart1_busy;
extern QueueHandle_t g_can_queue;
extern QueueHandle_t g_log_queue;
extern SemaphoreHandle_t g_log_semap;

void App_Init(void);

void App_Start(void);

void App_Loop(void);

void App_Error_Handler(uint32_t code);

/* 采样周期由 0x10 命令设置，范围 SAMPLE_PERIOD_MIN_MS~SAMPLE_PERIOD_MAX_MS */
void App_SetSamplePeriod(uint16_t period_ms);
uint16_t App_GetSamplePeriod(void);
uint16_t App_GetValidSampleCount(void);

#endif
