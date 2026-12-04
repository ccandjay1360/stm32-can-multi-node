#include "board.h"

void Board_LED_Init(void)
{
    /* MX_GPIO_Init() configures the CubeMX LED pin before App_Init(). */
}

void Board_LED_Toggle(void)
{
#if BOARD_LED_ENABLED
    HAL_GPIO_TogglePin(BOARD_LED_PORT, BOARD_LED_PIN);
#endif
}
