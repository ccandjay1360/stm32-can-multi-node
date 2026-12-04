#ifndef __BSP_TOUCH_H
#define __BSP_TOUCH_H

#include "app.h"
#include <stdbool.h>

bool Bsp_Touch_Init(void);
bool Bsp_Touch_Read(uint16_t *x, uint16_t *y);

#endif
