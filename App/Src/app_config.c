#include "app_config.h"
#include "FreeRTOS.h"
#include "task.h"

static app_config_t config;

void App_Config_InitDefaults(void)
{
    config.heartbeat_timeout_ms = 2000U;
    config.poll_period_ms = 3000U;
}

bool App_Config_IsValid(const app_config_t *config)
{
    if (config == NULL)
    {
        return false;
    }
    if (config->heartbeat_timeout_ms < 1500U || config->heartbeat_timeout_ms > 60000U)
    {
        return false;
    }
    if (config->poll_period_ms < 1000U || config->poll_period_ms > 60000U)
    {
        return false;
    }
    return true;
}

void App_Config_Get(app_config_t *out)
{
    if (out == NULL)
    {
        return;
    }
    taskENTER_CRITICAL();
    out->heartbeat_timeout_ms = config.heartbeat_timeout_ms;
    out->poll_period_ms = config.poll_period_ms;
    taskEXIT_CRITICAL();
}

void App_Config_Apply(app_config_t *cfg)
{
    if (cfg == NULL)
    {
        return;
    }
    taskENTER_CRITICAL();
    config.heartbeat_timeout_ms = cfg->heartbeat_timeout_ms;
    config.poll_period_ms = cfg->poll_period_ms;
    taskEXIT_CRITICAL();
}
