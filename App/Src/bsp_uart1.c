#include "bsp_uart1.h"
#include "cmsis_os2.h"
#include <stdarg.h>
#include <stdbool.h>
#include <stdio.h>

static osMutexId_t uart1_mutex;
osMessageQueueId_t print_queue;
uint8_t Bsp_Uart1_Init(void)
{
    uart1_mutex = osMutexNew(NULL);
    if (uart1_mutex == NULL)
    {
        return 0;
    }
    print_queue = osMessageQueueNew(PRINT_QUEUE_LEN, sizeof(PrintMsg_t), NULL);
    if (print_queue == NULL)
    {
        return 0;
    }
    return 1;
}

bool Printf(const char *fmt, ...)
{
    PrintMsg_t msg = {0};
    if (fmt == NULL)
        return false;

    va_list args;
    if (osMutexAcquire(uart1_mutex, osWaitForever) != osOK)
        return false;

    va_start(args, fmt);
    vsnprintf(msg.data, sizeof(msg.data), fmt, args);
    va_end(args);
    osStatus_t status = osMessageQueuePut(print_queue, msg.data, 0, 0);
    osMutexRelease(uart1_mutex);
    return status == osOK;
}
