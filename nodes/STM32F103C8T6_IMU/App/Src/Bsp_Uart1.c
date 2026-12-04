#include "bsp_uart1.h"
#include "FreeRTOS.h"
#include "app.h"
#include "queue.h"
#include "usart.h"
#include <stdarg.h>
#include <stdio.h>

static uint32_t g_print_lost_cnt;

void Printf(const char *fmt, ...)
{
    PrintMsg_t msg;
    va_list args;

    va_start(args, fmt);
    vsnprintf(msg.data, sizeof(msg.data), fmt, args);
    va_end(args);

    if (xQueueSend(g_log_queue, &msg, 50) != pdPASS)
    {
        g_print_lost_cnt++;
    }
}
