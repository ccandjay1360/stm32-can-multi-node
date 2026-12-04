#ifndef __BSP_FLASH_H
#define __BSP_FLASH_H
#include "app.h"
#include <stdbool.h>

bool Bsp_Flash_ReadId(uint32_t *jedec_id);

bool Bsp_Flash_ReadStatus1(uint8_t *status);

bool Bsp_Flash_WaitReady(uint32_t timeout_ms);

bool Bsp_Flash_WriteEnable(void);

bool Bsp_Flash_Read(uint32_t addr, uint8_t *buf, uint16_t len);

bool Bsp_Flash_EraseSector(uint32_t sector_address);

bool Bsp_Flash_PageProgram(uint32_t addr, const uint8_t *buf, uint16_t len);

bool Bsp_Flash_Write(uint32_t addr, const uint8_t *buf, uint32_t len);

#endif
