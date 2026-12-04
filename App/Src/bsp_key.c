#include "bsp_key.h"
#include "main.h"

#define KEY_SCAN_MS       10U   /* Key_Task 扫描间隔 */
#define KEY_DEBOUNCE_CNT  4U    /* 连续 4 次一致即认为稳定（约 40 ms） */
#define KEY_DOUBLE_MS     400U  /* 双击窗口：从首次按下起算 */
#define KEY_GUARD_MS      250U  /* 事件保护间隔：抑制抖动导致的连续上报 */

void Bsp_Key_Init(void)
{
    __HAL_RCC_GPIOE_CLK_ENABLE();

    GPIO_InitTypeDef GPIO_Init_Structure = {0};
    GPIO_Init_Structure.Mode = GPIO_MODE_INPUT;
    GPIO_Init_Structure.Pin = GPIO_PIN_4 | GPIO_PIN_3 | GPIO_PIN_2;
    GPIO_Init_Structure.Pull = GPIO_PULLUP;
    GPIO_Init_Structure.Speed = GPIO_SPEED_FREQ_LOW;

    HAL_GPIO_Init(GPIOE, &GPIO_Init_Structure);
}
/*按键逻辑笔记
这是一个常用的按键逻辑，主要通过当前按键情况 raw 和 稳定状态 stable 作比较
当连续多次raw相同时，更新当前稳定状态 stable ,只有 raw == 1，并且稳定状态也等于 1 时才算按键按下
*/
int8_t Bsp_Key_Scan(void)
{
    static uint32_t s_press_ms[3];
    static uint32_t s_last_emit_ms[3];
    static uint8_t s_wait[3];
    static uint8_t s_stable[3] = {0, 0, 0};
    uint8_t raw[3];
    uint16_t pin_arr[3] = {GPIO_PIN_4, GPIO_PIN_3, GPIO_PIN_2};
    static uint8_t s_count[3] = {0, 0, 0};
    int8_t key_ret = -1;
    uint32_t now = HAL_GetTick();

    for (uint8_t i = 0; i < 3; i++)
    {
        raw[i] = (HAL_GPIO_ReadPin(GPIOE, pin_arr[i]) == GPIO_PIN_RESET) ? 1 : 0;

        if (raw[i] == s_stable[i])
        {
            s_count[i] = 0;
        }
        else
        {
            s_count[i]++;
            if (s_count[i] >= KEY_DEBOUNCE_CNT)
            {
                if (raw[i] == 1)
                {
                    /* 事件保护间隔：一次上报后 KEY_GUARD_MS 内的新按下边沿视为抖动，丢弃 */
                    if ((now - s_last_emit_ms[i]) >= KEY_GUARD_MS)
                    {
                        if (s_wait[i] == 1)
                        {
                            s_wait[i] = 0;
                            s_last_emit_ms[i] = now;
                            key_ret = 100 + i;
                        }
                        else
                        {
                            s_wait[i] = 1;
                            s_press_ms[i] = now;
                        }
                    }
                }
                /* 关键：稳定状态必须更新，否则 count 永远 >= 阈值，会每 10 ms 重复判定一次边沿 */
                s_stable[i] = raw[i];
                s_count[i] = 0;
            }
        }
    }
    for (uint8_t i = 0; i < 3; i++)
    {
        if (key_ret < 0 && s_wait[i] && ((now - s_press_ms[i]) >= KEY_DOUBLE_MS))
        {
            s_wait[i] = 0;
            s_last_emit_ms[i] = now;
            key_ret = i;
            break;
        }
    }

    return key_ret;
}
