#ifndef __BSP_UART_H
#define __BSP_UART_H
#include "main.h"
#include <stdbool.h>

#define PRINT_STRING_SIZE   64

#define UART1_RING_BUF_SIZE 32

typedef struct
{
    char data[PRINT_STRING_SIZE];
} PrintMsg_t;

typedef struct
{
    PrintMsg_t print_msg[UART1_RING_BUF_SIZE];
    int16_t push_index;
    uint16_t pop_index;
} Uart1_Ring_t;

void Printf(const char *fmt, ...);

bool Uart1_ring_pop(PrintMsg_t *Msg);



#endif
