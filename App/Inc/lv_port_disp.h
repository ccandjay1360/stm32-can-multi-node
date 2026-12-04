#ifndef APP_LV_PORT_DISP_H
#define APP_LV_PORT_DISP_H

#include "app.h" /* 带出 uint8_t / uint16_t 这些公共类型 */

/* LVGL 显示接口初始化：建 display、给缓冲、注册 flush 回调。
 * 必须在 lv_init() 之后再调用（lv_init 由 UITask 先调）。 */
void Lv_Port_Disp_Init(void);

#endif
