#include "lv_port_tick.h"
#include "app.h"
#include "lvgl.h"

static uint32_t tick_get_cb(void)
{
    return HAL_GetTick();
}
void Lv_Port_Tick_Init(void)
{
    lv_tick_set_cb(tick_get_cb);
}
