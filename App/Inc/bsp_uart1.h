#ifndef __BSP_UART_H
#define __BSP_UART_H
#include <stdbool.h>
#include "cmsis_os2.h"

#define PRINT_QUEUE_LEN   24
#define PRINT_STRING_SIZE 128

typedef struct
{
    char data[PRINT_STRING_SIZE];
} PrintMsg_t;

extern osMessageQueueId_t print_queue;

uint8_t Bsp_Uart1_Init(void);

bool Printf(const char *fmt, ...);

#endif
