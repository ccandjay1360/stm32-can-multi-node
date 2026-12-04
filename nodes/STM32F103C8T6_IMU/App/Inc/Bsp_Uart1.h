#ifndef BSP_UART_H
#define BSP_UART_H

#define PRINT_STRING_SIZE 64U

typedef struct
{
    char data[PRINT_STRING_SIZE];
} PrintMsg_t;

void Printf(const char *fmt, ...);

#endif
