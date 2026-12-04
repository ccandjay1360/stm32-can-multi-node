#ifndef APP_APPLICATION_H
#define APP_APPLICATION_H
#include "main.h"
#include "cmsis_os2.h"
#include <stdbool.h>

extern osMessageQueueId_t g_can_proto_reqeust_q;

void APP_Init(void);

void APP_Task_Start(void);

void Boot_Fail(uint8_t error_code);

void flash_test(void);

void App_Watchdog_Check(void);

#endif
