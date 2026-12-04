#ifndef __CONFIG_STORE_H
#define __CONFIG_STORE_H
#include "app.h"
#include "app_config.h"

bool Config_Store_Save(const app_config_t *config);

bool Config_Store_Load(app_config_t *out);

#endif
