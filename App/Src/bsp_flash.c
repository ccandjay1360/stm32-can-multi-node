#include "bsp_flash.h"
#include "FreeRTOS.h"
#include "bsp_uart1.h"
#include "spi.h"
#include "task.h"

#define FLASH_CAPACITY_BYTES 0x01000000U

void Pull_Down_F_CS(void)
{
    HAL_GPIO_WritePin(F_CS_GPIO_Port, F_CS_Pin, GPIO_PIN_RESET);
}

void Pull_Up_F_CS(void)
{
    HAL_GPIO_WritePin(F_CS_GPIO_Port, F_CS_Pin, GPIO_PIN_SET);
}

bool Bsp_Flash_WaitReady(uint32_t timeout_ms)
{
    uint32_t now = HAL_GetTick();
    uint8_t status;
    while (1)
    {
        if (!Bsp_Flash_ReadStatus1(&status))
        {
            return false;
        }
        if ((status & 0x01) == 0)
        {
            return true;
        }
        if (HAL_GetTick() - now >= timeout_ms)
        {
            return false;
        }
        if (xTaskGetSchedulerState() == taskSCHEDULER_NOT_STARTED)
            HAL_Delay(1);
        else
            vTaskDelay(1);
    }
}

bool Bsp_Flash_WriteEnable(void)
{
    uint8_t status;
    if (!Bsp_Flash_ReadStatus1(&status))
    {
        return false;
    }
    if ((status & 0x01) == 1)
    {
        return false;
    }
    Pull_Down_F_CS();
    uint8_t command = 0x06;
    if (HAL_SPI_Transmit(&hspi1, &command, 1, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    Pull_Up_F_CS();

    if (!Bsp_Flash_ReadStatus1(&status))
    {
        return false;
    }

    if ((status & 0x02) != 0)
    {
        return true;
    }
    return false;
}

bool Bsp_Flash_ReadId(uint32_t *jedec_id)
{
    static uint8_t tx_data[4] = {0x9F, 0xFF, 0xFF, 0xFF};
    static uint8_t rx_data[4] = {0};
    Pull_Down_F_CS();
    if (HAL_SPI_TransmitReceive(&hspi1, tx_data, rx_data, 4, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    Pull_Up_F_CS();
    *jedec_id = ((uint32_t)rx_data[1] << 16) | ((uint32_t)rx_data[2] << 8) | ((uint32_t)rx_data[3]);
    return true;
}

bool Bsp_Flash_ReadStatus1(uint8_t *status)
{
    static uint8_t tx_data[2] = {0x05, 0xFF};
    static uint8_t rx_data[2] = {0};
    Pull_Down_F_CS();
    if (HAL_SPI_TransmitReceive(&hspi1, tx_data, rx_data, 2, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    Pull_Up_F_CS();
    *status = rx_data[1];
    return true;
}

bool Bsp_Flash_Read(uint32_t addr, uint8_t *buf, uint16_t len)
{
    uint8_t command[4] = {0x03, (addr >> 16), (addr >> 8), addr};

    if (buf == NULL)
        return false;

    if (len < 1 || len > 256)
        return false;

    if (addr >= FLASH_CAPACITY_BYTES)
        return false;

    if (addr + len > FLASH_CAPACITY_BYTES)
        return false;

    if (!Bsp_Flash_WaitReady(50))
        return false;
    for (uint16_t i = 0; i < len; i++)
    {
        buf[i] = 0xFF;
    }
    Pull_Down_F_CS();
    if (HAL_SPI_Transmit(&hspi1, command, 4, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    if (HAL_SPI_Receive(&hspi1, buf, len, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    Pull_Up_F_CS();
    return true;
}

bool Bsp_Flash_EraseSector(uint32_t sector_address)
{
    uint8_t command[4] = {0x20, (sector_address >> 16), (sector_address >> 8), sector_address};
    if (sector_address >= FLASH_CAPACITY_BYTES || sector_address % 4096 != 0)
    {
        return false;
    }

    if (!Bsp_Flash_WaitReady(50))
    {
        return false;
    }

    if (!Bsp_Flash_WriteEnable())
    {
        return false;
    }
    Pull_Down_F_CS();
    if (HAL_SPI_Transmit(&hspi1, command, 4, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    Pull_Up_F_CS();

    return Bsp_Flash_WaitReady(1000);
}

bool Bsp_Flash_PageProgram(uint32_t addr, const uint8_t *buf, uint16_t len)
{
    uint8_t command[4] = {0x02, (addr >> 16), (addr >> 8), addr};

    if (buf == NULL || (len < 1 || len > 256))
        return false;

    if (addr >= FLASH_CAPACITY_BYTES || addr + len > FLASH_CAPACITY_BYTES)
        return false;

    if (len > (256 - addr % 256))
        return false;

    if (!Bsp_Flash_WaitReady(100))
        return false;

    if (!Bsp_Flash_WriteEnable())
        return false;

    Pull_Down_F_CS();
    if (HAL_SPI_Transmit(&hspi1, command, 4, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    if (HAL_SPI_Transmit(&hspi1, buf, len, 100) != HAL_OK)
    {
        Pull_Up_F_CS();
        return false;
    }
    Pull_Up_F_CS();

    return Bsp_Flash_WaitReady(100);
}

bool Bsp_Flash_Write(uint32_t addr, const uint8_t *buf, uint32_t len)
{

    uint16_t chunk = 0;
    if (buf == NULL || len == 0)
        return false;

    if (addr >= FLASH_CAPACITY_BYTES || len > FLASH_CAPACITY_BYTES - addr)
        return false;

    uint32_t remaining = len;
    while (remaining != 0)
    {
        uint16_t page_remaining = 256 - addr % 256;
        chunk = page_remaining < remaining ? page_remaining : remaining;
        if (!Bsp_Flash_PageProgram(addr, buf, chunk))
        {
            return false;
        }
        addr += chunk;
        buf += chunk;
        remaining -= chunk;
    }
    return true;
}
