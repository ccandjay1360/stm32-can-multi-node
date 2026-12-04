#ifndef __APP_CONFIG_H
#define __APP_CONFIG_H
#include "app.h"

typedef struct
{
    uint32_t poll_period_ms;
    uint32_t heartbeat_timeout_ms;
} app_config_t;

void App_Config_InitDefaults(void);

bool App_Config_IsValid(const app_config_t *config);

void App_Config_Get(app_config_t *out);

void App_Config_Apply(app_config_t *cfg);
#endif
