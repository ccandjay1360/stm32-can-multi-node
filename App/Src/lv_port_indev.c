#include "lv_port_indev.h"
#include "bsp_touch.h"
#include "bsp_uart1.h"
#include "lvgl.h"

static lv_indev_t *s_touch_indev;

static void Touch_ReadCallback(lv_indev_t *indev, lv_indev_data_t *data)
{
    static lv_point_t last_point;
    static bool was_pressed;
    uint16_t x, y;
    LV_UNUSED(indev);

    if (Bsp_Touch_Read(&x, &y))
    {
        last_point.x = x;
        last_point.y = y;
        data->state = LV_INDEV_STATE_PRESSED;
        if (!was_pressed)
        {
            Printf("touch press x=%u y=%u", (unsigned)x, (unsigned)y);
        }
        was_pressed = true;
    }
    else
    {
        data->state = LV_INDEV_STATE_RELEASED;
        was_pressed = false;
    }
    data->point = last_point;
}

bool Lv_Port_Indev_Init(void)
{
    if (!Bsp_Touch_Init())
    {
        return false;
    }

    s_touch_indev = lv_indev_create();
    if (s_touch_indev == NULL)
    {
        return false;
    }
    lv_indev_set_type(s_touch_indev, LV_INDEV_TYPE_POINTER);
    lv_indev_set_read_cb(s_touch_indev, Touch_ReadCallback);
    Printf("lvgl touch input ready");
    return true;
}
