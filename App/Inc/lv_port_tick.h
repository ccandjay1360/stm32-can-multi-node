#ifndef APP_LV_PORT_TICK_H
#define APP_LV_PORT_TICK_H

/* 把 LVGL 的时间源接到 HAL_GetTick()。
 * 必须在 lv_init() 之后调用（LVGL 内核建好后才注册回调）。 */
void Lv_Port_Tick_Init(void);

#endif
