#include "config_store.h"
#include "app_config.h"
#include "bsp_flash.h"

static uint16_t Crc16(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFFU;

    for (uint16_t i = 0; i < length; i++)
    {
        crc ^= data[i];

        for (uint8_t bit = 0; bit < 8; bit++)
        {
            if ((crc & 1U) != 0U)
                crc = (crc >> 1) ^ 0xA001U;
            else
                crc >>= 1;
        }
    }

    return crc;
}
bool Config_Store_Save(const app_config_t *config)
{
    uint8_t flash_store[14] = {0};
    if (!App_Config_IsValid(config))
    {
        return false;
    }
    flash_store[0] = 0x43;
    flash_store[1] = 0x46;
    flash_store[2] = 0x47;
    flash_store[3] = 0x31;

    flash_store[4] = (uint8_t)(config->poll_period_ms);
    flash_store[5] = (uint8_t)(config->poll_period_ms >> 8);
    flash_store[6] = (uint8_t)(config->poll_period_ms >> 16);
    flash_store[7] = (uint8_t)(config->poll_period_ms >> 24);

    flash_store[8] = (uint8_t)(config->heartbeat_timeout_ms);
    flash_store[9] = (uint8_t)(config->heartbeat_timeout_ms >> 8);
    flash_store[10] = (uint8_t)(config->heartbeat_timeout_ms >> 16);
    flash_store[11] = (uint8_t)(config->heartbeat_timeout_ms >> 24);

    uint16_t crc = Crc16(flash_store, 12);

    flash_store[12] = (uint8_t)crc;
    flash_store[13] = (uint8_t)(crc >> 8);

    if (!Bsp_Flash_EraseSector(0x00010000))
    {
        return false;
    }

    if (!Bsp_Flash_PageProgram(0x00010000, flash_store, 14))
    {
        return false;
    }
    uint8_t store_read[14] = {0};
    if (!Bsp_Flash_Read(0x00010000, store_read, 14))
    {
        return false;
    }
    for (uint8_t i = 0; i < 14; i++)
    {
        if (flash_store[i] != store_read[i])
        {
            return false;
        }
    }
    return true;
}

bool Config_Store_Load(app_config_t *out)
{
    uint8_t store_load[14] = {0};
    if (out == NULL)
    {
        return false;
    }

    if (!Bsp_Flash_Read(0x00010000, store_load, 14))
    {
        return false;
    }

    if (store_load[0] != 0x43 || store_load[1] != 0x46 || store_load[2] != 0x47 || store_load[3] != 0x31)
    {
        return false;
    }
    uint16_t crc = Crc16(store_load, 12);
    if (crc != ((uint16_t)store_load[12] | ((uint16_t)store_load[13] << 8)))
    {
        return false;
    }

    app_config_t candidate = {0};

    candidate.poll_period_ms = ((uint32_t)store_load[7] << 24) |
                               ((uint32_t)store_load[6] << 16) |
                               ((uint32_t)store_load[5] << 8) |
                               ((uint32_t)store_load[4]);

    candidate.heartbeat_timeout_ms = ((uint32_t)store_load[11] << 24) |
                                     ((uint32_t)store_load[10] << 16) |
                                     ((uint32_t)store_load[9] << 8) |
                                     ((uint32_t)store_load[8]);

    if (!App_Config_IsValid(&candidate))
    {
        return false;
    }

    *out = candidate;

    return true;
}
