#include "LED.h"
#include "app.h"
#include "main.h"
volatile uint32_t g_heartbeat = 0;
volatile uint32_t g_error_code = 0;

void LED_Init(void)
{
    HAL_GPIO_WritePin(Heart_LED_GPIO_Port, Heart_LED_Pin, GPIO_PIN_SET);
    HAL_GPIO_WritePin(LOG_LED_GPIO_Port, LOG_LED_Pin, GPIO_PIN_SET);
}

void Heart_LED_ON(void)
{
    HAL_GPIO_WritePin(Heart_LED_GPIO_Port, Heart_LED_Pin, GPIO_PIN_RESET);
}

void Heart_LED_OFF(void)
{
    HAL_GPIO_WritePin(Heart_LED_GPIO_Port, Heart_LED_Pin, GPIO_PIN_SET);
}
void Heart_LED_SET(LED_State_t state)
{
    HAL_GPIO_WritePin(Heart_LED_GPIO_Port, Heart_LED_Pin, state ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void Heart_LED_Toggle(void)
{
    HAL_GPIO_TogglePin(Heart_LED_GPIO_Port, Heart_LED_Pin);
}

void Log_LED_ON(void)
{
    HAL_GPIO_WritePin(LOG_LED_GPIO_Port, LOG_LED_Pin, GPIO_PIN_RESET);
}

void Log_LED_OFF(void)
{
    HAL_GPIO_WritePin(LOG_LED_GPIO_Port, LOG_LED_Pin, GPIO_PIN_SET);
}
void Log_LED_SET(LED_State_t state)
{
    HAL_GPIO_WritePin(LOG_LED_GPIO_Port, LOG_LED_Pin, state ? GPIO_PIN_RESET : GPIO_PIN_SET);
}

void Log_LED_Toggle(void)
{
    HAL_GPIO_TogglePin(LOG_LED_GPIO_Port, LOG_LED_Pin);
}
