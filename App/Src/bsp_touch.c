#include "bsp_touch.h"
#include "bsp_uart1.h"
#include "main.h"

#define TOUCH_I2C_WRITE_COMMAND  0x70U
#define TOUCH_I2C_READ_COMMAND   0x71U
#define TOUCH_REG_DEVICE_MODE    0x00U
#define TOUCH_REG_POINTS         0x02U
#define TOUCH_REG_CHIP_ID        0xA3U
#define TOUCH_REG_INTERRUPT_MODE 0xA4U
#define TOUCH_REG_FIRMWARE_ID    0xA6U
#define TOUCH_RAW_X_MAX          320U
#define TOUCH_RAW_Y_MAX          480U

#define TOUCH_SCL_PORT GPIOB
#define TOUCH_SCL_PIN  GPIO_PIN_0
#define TOUCH_SDA_PORT GPIOF
#define TOUCH_SDA_PIN  GPIO_PIN_11
#define TOUCH_INT_PORT GPIOB
#define TOUCH_INT_PIN  GPIO_PIN_1
#define TOUCH_RST_PORT GPIOC
#define TOUCH_RST_PIN  GPIO_PIN_13

static bool s_touch_ready;

static void I2cDelay(void)
{
    for (volatile uint8_t i = 0U; i < 100U; i++)
    {
        __NOP();
    }
}

static void I2cSetScl(GPIO_PinState state)
{
    HAL_GPIO_WritePin(TOUCH_SCL_PORT, TOUCH_SCL_PIN, state);
}

static void I2cSetSda(GPIO_PinState state)
{
    HAL_GPIO_WritePin(TOUCH_SDA_PORT, TOUCH_SDA_PIN, state);
}

static void I2cStart(void)
{
    I2cSetSda(GPIO_PIN_SET);
    I2cSetScl(GPIO_PIN_SET);
    I2cDelay();
    I2cSetSda(GPIO_PIN_RESET);
    I2cDelay();
    I2cSetScl(GPIO_PIN_RESET);
    I2cDelay();
}

static void I2cStop(void)
{
    I2cSetScl(GPIO_PIN_RESET);
    I2cSetSda(GPIO_PIN_RESET);
    I2cDelay();
    I2cSetScl(GPIO_PIN_SET);
    I2cDelay();
    I2cSetSda(GPIO_PIN_SET);
    I2cDelay();
}

static bool I2cWriteByte(uint8_t value)
{
    for (uint8_t bit = 0U; bit < 8U; bit++)
    {
        I2cSetScl(GPIO_PIN_RESET);
        I2cSetSda((value & 0x80U) != 0U ? GPIO_PIN_SET : GPIO_PIN_RESET);
        I2cDelay();
        I2cSetScl(GPIO_PIN_SET);
        I2cDelay();
        value <<= 1;
    }

    I2cSetScl(GPIO_PIN_RESET);
    I2cSetSda(GPIO_PIN_SET);
    I2cDelay();
    I2cSetScl(GPIO_PIN_SET);
    I2cDelay();
    bool acknowledged = (HAL_GPIO_ReadPin(TOUCH_SDA_PORT, TOUCH_SDA_PIN) == GPIO_PIN_RESET);
    I2cSetScl(GPIO_PIN_RESET);
    return acknowledged;
}

static uint8_t I2cReadByte(bool acknowledge)
{
    uint8_t value = 0U;
    I2cSetSda(GPIO_PIN_SET);

    for (uint8_t bit = 0U; bit < 8U; bit++)
    {
        value <<= 1;
        I2cSetScl(GPIO_PIN_SET);
        I2cDelay();
        if (HAL_GPIO_ReadPin(TOUCH_SDA_PORT, TOUCH_SDA_PIN) == GPIO_PIN_SET)
        {
            value |= 1U;
        }
        I2cSetScl(GPIO_PIN_RESET);
        I2cDelay();
    }

    I2cSetSda(acknowledge ? GPIO_PIN_RESET : GPIO_PIN_SET);
    I2cDelay();
    I2cSetScl(GPIO_PIN_SET);
    I2cDelay();
    I2cSetScl(GPIO_PIN_RESET);
    I2cDelay();
    I2cSetSda(GPIO_PIN_SET);
    return value;
}

static bool Touch_WriteRegister(uint8_t reg, uint8_t value)
{
    I2cStart();
    bool success = I2cWriteByte(TOUCH_I2C_WRITE_COMMAND) &&
                   I2cWriteByte(reg) &&
                   I2cWriteByte(value);
    I2cStop();
    return success;
}

static bool Touch_ReadRegisters(uint8_t reg, uint8_t *data, uint8_t length)
{
    if (data == NULL || length == 0U)
    {
        return false;
    }

    I2cStart();
    bool success = I2cWriteByte(TOUCH_I2C_WRITE_COMMAND) && I2cWriteByte(reg);
    if (success)
    {
        I2cStart();
        success = I2cWriteByte(TOUCH_I2C_READ_COMMAND);
    }
    if (success)
    {
        for (uint8_t i = 0U; i < length; i++)
        {
            data[i] = I2cReadByte(i + 1U < length);
        }
    }
    I2cStop();
    return success;
}

static void Touch_Reset(void)
{
    GPIO_InitTypeDef init = {0};

    __HAL_RCC_GPIOB_CLK_ENABLE();
    __HAL_RCC_GPIOC_CLK_ENABLE();
    __HAL_RCC_GPIOF_CLK_ENABLE();

    HAL_GPIO_WritePin(TOUCH_SCL_PORT, TOUCH_SCL_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(TOUCH_SDA_PORT, TOUCH_SDA_PIN, GPIO_PIN_SET);
    HAL_GPIO_WritePin(TOUCH_RST_PORT, TOUCH_RST_PIN, GPIO_PIN_SET);

    init.Pin = TOUCH_SCL_PIN;
    init.Mode = GPIO_MODE_OUTPUT_OD;
    init.Pull = GPIO_PULLUP;
    init.Speed = GPIO_SPEED_FREQ_VERY_HIGH;
    HAL_GPIO_Init(TOUCH_SCL_PORT, &init);

    init.Pin = TOUCH_SDA_PIN;
    HAL_GPIO_Init(TOUCH_SDA_PORT, &init);

    init.Pin = TOUCH_RST_PIN;
    init.Mode = GPIO_MODE_OUTPUT_PP;
    HAL_GPIO_Init(TOUCH_RST_PORT, &init);

    init.Pin = TOUCH_INT_PIN;
    init.Mode = GPIO_MODE_INPUT;
    init.Pull = GPIO_PULLUP;
    HAL_GPIO_Init(TOUCH_INT_PORT, &init);

    HAL_GPIO_WritePin(TOUCH_RST_PORT, TOUCH_RST_PIN, GPIO_PIN_RESET);
    HAL_Delay(20U);
    HAL_GPIO_WritePin(TOUCH_RST_PORT, TOUCH_RST_PIN, GPIO_PIN_SET);
    HAL_Delay(100U);
}

bool Bsp_Touch_Init(void)
{
    uint8_t chip_id = 0U;
    uint8_t firmware_id = 0U;
    s_touch_ready = false;

    Touch_Reset();
    if (!Touch_ReadRegisters(TOUCH_REG_CHIP_ID, &chip_id, 1U) ||
        !Touch_ReadRegisters(TOUCH_REG_FIRMWARE_ID, &firmware_id, 1U))
    {
        Printf("FT6336U I2C no response (addr=0x38 SCL=PB0 SDA=PF11)");
        return false;
    }

    /* Normal operating mode and polling mode; INT remains an input. */
    if (!Touch_WriteRegister(TOUCH_REG_DEVICE_MODE, 0U) ||
        !Touch_WriteRegister(TOUCH_REG_INTERRUPT_MODE, 0U))
    {
        Printf("FT6336U mode setup failed");
        return false;
    }

    s_touch_ready = true;
    Printf("FT6336U touch ready addr=0x38 chip=0x%02X fw=0x%02X",
           (unsigned)chip_id, (unsigned)firmware_id);
    return true;
}

bool Bsp_Touch_Read(uint16_t *x, uint16_t *y)
{
    static uint8_t last_points = 0xFFU;
    static bool read_error_reported;
    /* Read TD_STATUS and the first point together (registers 0x02..0x06). */
    uint8_t frame[5];
    const uint8_t *point_data = &frame[1];

    if (x == NULL || y == NULL || !s_touch_ready)
    {
        return false;
    }

    if (!Touch_ReadRegisters(TOUCH_REG_POINTS, frame, sizeof(frame)))
    {
        if (!read_error_reported)
        {
            Printf("FT6336U frame read failed");
            read_error_reported = true;
        }
        return false;
    }
    read_error_reported = false;

    uint8_t point_count = frame[0] & 0x0FU;
    if (point_count != last_points)
    {
        Printf("FT6336U points=%u", (unsigned)point_count);
        last_points = point_count;
    }
    if (point_count == 0U || point_count > 2U)
    {
        return false;
    }

    /* FT event: 0 = down, 1 = up, 2 = contact, 3 = reserved. */
    uint8_t event = point_data[0] >> 6;
    if (event == 1U || event == 3U)
    {
        return false;
    }

    uint16_t raw_x = (uint16_t)(((uint16_t)(point_data[0] & 0x0FU) << 8) | point_data[1]);
    uint16_t raw_y = (uint16_t)(((uint16_t)(point_data[2] & 0x0FU) << 8) | point_data[3]);
    if (raw_x >= TOUCH_RAW_X_MAX || raw_y >= TOUCH_RAW_Y_MAX)
    {
        return false;
    }

    /* This FT6336U panel matches the current LCD portrait orientation directly.
     * Mirroring X moves the right-side HISTORY hit area to the left side. */
    *x = raw_x;
    *y = raw_y;
    return true;
}
