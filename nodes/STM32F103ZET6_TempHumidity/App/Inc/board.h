#ifndef APP_BOARD_H
#define APP_BOARD_H
#include "main.h"
/* STM32F103ZET6 board unspecified: LED disabled. PC13 is only an example. */
#define BOARD_LED_ENABLED 0
#define BOARD_LED_PORT GPIOC
#define BOARD_LED_PIN GPIO_PIN_13
#define BOARD_LED_ACTIVE_LOW 1
/* Change this clock macro together with BOARD_LED_PORT. */
#define BOARD_LED_CLOCK_ENABLE() __HAL_RCC_GPIOC_CLK_ENABLE()

extern volatile uint32_t g_heartbeat;
extern volatile uint32_t g_error_code;
void Board_LED_Init(void);
void Board_LED_Toggle(void);
void App_Error_Handler(uint32_t code);
#endif
