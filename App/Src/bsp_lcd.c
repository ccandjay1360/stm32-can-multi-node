#include "bsp_lcd.h"
#include "bsp_uart1.h" /* Printf() */

/* ── 屏幕接法（正点原子探索者 V3，来自 Docs/resource-map.md:132-138，已确认）──
 * FSMC_NE4 = PG12 片选 ; FSMC_A6 = PF12 命令/数据 ; FSMC_NWE = PD5 ; FSMC_NOE = PD4
 * 数据线 D0~D15 = PD14/PD15/PD0/PD1/PE7~PE15/PD8/PD9/PD10
 * 背光 = PB15（高电平点亮）
 * 这些引脚由 FSMC 控制器接管，代码只需把它们配成 AF12，数据由硬件驱动。 */
#define LCD_BL_PORT GPIOB      /* 背光所在端口 */
#define LCD_BL_PIN GPIO_PIN_15 /* 背光引脚：高 = 亮（手册 P25） */

/* 直接访问 FSMC 的 NE4 地址窗口：写命令/写数据都靠"访问不同地址"来区分 RS */
#define LCD_CMD (*(volatile uint16_t *)LCD_CMD_ADDR)   /* RS = 0 → 命令 */
#define LCD_DATA (*(volatile uint16_t *)LCD_DATA_ADDR) /* RS = 1 → 数据 */

uint16_t g_lcd_id = 0U; /* 读到的屏 ID，Bsp_Lcd_Init 里填 */

/* ---------- 最底层：写命令 / 写数据 / 读数据 ---------- */

static void lcd_wr_cmd(uint16_t cmd)
{
    LCD_CMD = cmd; /* 访问命令地址 → FSMC 自动产生 RS=0 的写时序 */
}

static void lcd_wr_data(uint16_t data)
{
    LCD_DATA = data; /* 访问数据地址 → RS=1 */
}

static uint16_t lcd_rd_data(void)
{
    return LCD_DATA; /* 读数据地址；读之前要保证 RD 时序够慢（已在 BTR4 里设 60） */
}

/* ---------- FSMC 引脚配置（GPIO 部分；FSMC 控制器由寄存器配） ---------- */

static void lcd_gpio_init(void)
{
    GPIO_InitTypeDef gpio = {0};

    __HAL_RCC_FSMC_CLK_ENABLE();  /* FSMC 控制器时钟（AHB3） */
    __HAL_RCC_GPIOD_CLK_ENABLE(); /* D0/D1/D13~D15 + NWE/NOE 在 D 口 */
    __HAL_RCC_GPIOE_CLK_ENABLE(); /* D4~D12 在 E 口 */
    __HAL_RCC_GPIOF_CLK_ENABLE(); /* A6 = PF12 */
    __HAL_RCC_GPIOG_CLK_ENABLE(); /* NE4 = PG12 */
    __HAL_RCC_GPIOB_CLK_ENABLE(); /* 背光 PB15 */

    gpio.Mode = GPIO_MODE_AF_PP; /* FSMC 信号全部是复用推挽 */
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_VERY_HIGH; /* 16 位并口翻转快，速度档要拉满 */
    gpio.Alternate = GPIO_AF12_FSMC;        /* F407 上 FSMC 全部落在 AF12 */

    /* 数据线 D0/D1 → PD14/PD15 */
    gpio.Pin = GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOD, &gpio);

    /* D2/D3 → PD0/PD1 */
    gpio.Pin = GPIO_PIN_0 | GPIO_PIN_1;
    HAL_GPIO_Init(GPIOD, &gpio);

    /* D13/D14/D15 → PD8/PD9/PD10 */
    gpio.Pin = GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10;
    HAL_GPIO_Init(GPIOD, &gpio);

    /* NWE = PD5、NOE = PD4 */
    gpio.Pin = GPIO_PIN_4 | GPIO_PIN_5;
    HAL_GPIO_Init(GPIOD, &gpio);

    /* D4~D12 → PE7~PE15 */
    gpio.Pin = GPIO_PIN_7 | GPIO_PIN_8 | GPIO_PIN_9 | GPIO_PIN_10 | GPIO_PIN_11 |
               GPIO_PIN_12 | GPIO_PIN_13 | GPIO_PIN_14 | GPIO_PIN_15;
    HAL_GPIO_Init(GPIOE, &gpio);

    /* A6 = PF12（决定命令/数据地址偏移） */
    gpio.Pin = GPIO_PIN_12;
    HAL_GPIO_Init(GPIOF, &gpio);

    /* NE4 = PG12（片选） */
    gpio.Pin = GPIO_PIN_12;
    HAL_GPIO_Init(GPIOG, &gpio);

    /* 背光：普通输出，先灭再亮（避免上电瞬间白屏闪） */
    gpio.Mode = GPIO_MODE_OUTPUT_PP;
    gpio.Pull = GPIO_NOPULL;
    gpio.Speed = GPIO_SPEED_FREQ_LOW;
    gpio.Pin = LCD_BL_PIN;
    HAL_GPIO_Init(LCD_BL_PORT, &gpio);
    HAL_GPIO_WritePin(LCD_BL_PORT, LCD_BL_PIN, GPIO_PIN_RESET);
}

/* ---------- FSMC 时序寄存器配置（NE4 = Bank1 的第 4 个 bank）----------
 * Bank1 有 4 个 bank，每个 bank 占 BTCR[] 两项：BCR 在 [ (n-1)*2 ]、BTR 在 [ (n-1)*2+1 ]。
 * NE4 → n = 4 → BCR 索引 6、BTR 索引 7；写时序在 Bank1E->BWTR[6]。
 * 时序值来自正点原子例程 lcd.c:685-696（已实测可用）。 */
static void lcd_fsmc_init(void)
{
    FSMC_Bank1->BTCR[6] = 0U; /* 先清零 BCR4，避免残留位 */
    FSMC_Bank1->BTCR[6] =
        FSMC_BCR4_MWID_0   /* MWID = 01 → 16 位数据宽度 */
        | FSMC_BCR4_WREN   /* 允许写操作 */
        | FSMC_BCR4_EXTMOD /* 扩展模式：读、写用不同时序 */
        | FSMC_BCR4_MBKEN; /* 使能该 bank */

    /* 读时序：ADDSET = 15、DATAST = 60（例程 lcd.c:685/687） */
    FSMC_Bank1->BTCR[7] = (15U << FSMC_BTR4_ADDSET_Pos) | (60U << FSMC_BTR4_DATAST_Pos);

    /* 写时序：ADDSET = 9、DATAST = 9（例程 lcd.c:692/694） */
    FSMC_Bank1E->BWTR[6] = (9U << FSMC_BWTR4_ADDSET_Pos) | (9U << FSMC_BWTR4_DATAST_Pos);
}

/* ---------- 读 ID：按 ST7796 → ILI9488 → ILI9341 顺序试 ---------- */

uint16_t Bsp_Lcd_ReadId(void)
{
    uint16_t id;

    lcd_wr_cmd(0xD3U);   /* 0xD3 = 读 ID 命令（ST7796 / ILI9488 / ILI9341 通用） */
    (void)lcd_rd_data(); /* 第 1 次读是 dummy（丢弃） */
    (void)lcd_rd_data(); /* 第 2 次读到 0x00 */
    id = lcd_rd_data();  /* 第 3 次是高字节：0x77 / 0x94 / 0x93 */
    id <<= 8;
    id |= lcd_rd_data(); /* 第 4 次是低字节：0x96 / 0x88 / 0x41 */

    return id; /* 0x7796 / 0x9488 / 0x9341；读到 0x0000 或 0xFFFF 说明没通 */
}

/* ---------- ST7796S 初始化（序列来自 lcd_ex.c:924-1021）---------- */

static void lcd_st7796_init(void)
{
    lcd_wr_cmd(0x01U); /* 软件复位：保证从确定的初始状态开始（MCU 复位时屏不一定断电） */
    osDelay(120U);     /* 复位后要等 120 ms */

    lcd_wr_cmd(0x11U); /* 退出睡眠 */
    osDelay(120U);     /* 等内部稳压稳定，手册要求 120 ms */

    /* MADCTL（0x36）：决定方向与颜色顺序，位定义见正点原子 lcd.c:312-359
     *   bit7 MY / bit6 MX / bit5 MV(交换 XY) / bit3 BGR
     * 竖屏 320x480 且 BGR：MV=0 + BGR=1 → 0x08（不交换 XY，面板原生竖屏）
     * 画面上下颠倒改 0x48（加 MY）；左右颠倒改 0x88（加 MX） */
    lcd_wr_cmd(0x36U);
    lcd_wr_data(0x08U);

    lcd_wr_cmd(0x3AU);  /* 像素格式 */
    lcd_wr_data(0x55U); /* 0x55 = 16 bit RGB565 */

    lcd_wr_cmd(0xF0U); /* 厂商命令集使能 */
    lcd_wr_data(0xC3U);
    lcd_wr_cmd(0xF0U);
    lcd_wr_data(0x96U);

    lcd_wr_cmd(0xB4U); /* 显示反相 / 扫描相关 */
    lcd_wr_data(0x01U);

    lcd_wr_cmd(0xB6U); /* Display Function Control */
    lcd_wr_data(0x0AU);
    lcd_wr_data(0xA2U);

    lcd_wr_cmd(0xB7U);
    lcd_wr_data(0xC6U);

    lcd_wr_cmd(0xB9U);
    lcd_wr_data(0x02U);
    lcd_wr_data(0xE0U);

    lcd_wr_cmd(0xC0U); /* Power Control 2 */
    lcd_wr_data(0x80U);
    lcd_wr_data(0x16U);

    lcd_wr_cmd(0xC1U); /* Power Control 3 */
    lcd_wr_data(0x19U);

    lcd_wr_cmd(0xC2U); /* Power Control 4 */
    lcd_wr_data(0xA7U);

    lcd_wr_cmd(0xC5U); /* VCOM 电压 */
    lcd_wr_data(0x16U);

    lcd_wr_cmd(0xE8U); /* 驱动时序 */
    lcd_wr_data(0x40U);
    lcd_wr_data(0x8AU);
    lcd_wr_data(0x00U);
    lcd_wr_data(0x00U);
    lcd_wr_data(0x29U);
    lcd_wr_data(0x19U);
    lcd_wr_data(0xA5U);
    lcd_wr_data(0x33U);

    lcd_wr_cmd(0xE0U); /* 正极性 gamma */
    lcd_wr_data(0xF0U);
    lcd_wr_data(0x07U);
    lcd_wr_data(0x0DU);
    lcd_wr_data(0x04U);
    lcd_wr_data(0x05U);
    lcd_wr_data(0x14U);
    lcd_wr_data(0x36U);
    lcd_wr_data(0x54U);
    lcd_wr_data(0x4CU);
    lcd_wr_data(0x38U);
    lcd_wr_data(0x13U);
    lcd_wr_data(0x14U);
    lcd_wr_data(0x2EU);
    lcd_wr_data(0x34U);

    lcd_wr_cmd(0xE1U); /* 负极性 gamma */
    lcd_wr_data(0xF0U);
    lcd_wr_data(0x10U);
    lcd_wr_data(0x14U);
    lcd_wr_data(0x0EU);
    lcd_wr_data(0x0CU);
    lcd_wr_data(0x08U);
    lcd_wr_data(0x35U);
    lcd_wr_data(0x44U);
    lcd_wr_data(0x4CU);
    lcd_wr_data(0x26U);
    lcd_wr_data(0x10U);
    lcd_wr_data(0x12U);
    lcd_wr_data(0x2CU);
    lcd_wr_data(0x32U);

    lcd_wr_cmd(0xF0U); /* 关厂商命令集 */
    lcd_wr_data(0x3CU);
    lcd_wr_cmd(0xF0U);
    lcd_wr_data(0x69U);

    osDelay(120U);

    /* 注意：这里**不发** 0x21（反色开）——本屏在 ESP32 工程里实测需要反色关。
     * 若上板后颜色像"底片"（黑变白），把下面这行换成 lcd_wr_cmd(0x21U); */
    lcd_wr_cmd(0x20U); /* 反色关 */

    lcd_wr_cmd(0x29U); /* 开显示 */
}

/* ---------- 对外接口 ---------- */

uint8_t Bsp_Lcd_Init(void)
{
    lcd_gpio_init(); /* 先配引脚，再配时序：引脚没配就访问 FSMC 地址会锁死总线 */
    lcd_fsmc_init();

    HAL_GPIO_WritePin(LCD_BL_PORT, LCD_BL_PIN, GPIO_PIN_SET); /* 背光先点亮，读 ID 才看得见现象 */

    g_lcd_id = Bsp_Lcd_ReadId();
    Printf("lcd id=%04X", (unsigned)g_lcd_id);

    if (g_lcd_id == 0x7796U) /* 本屏显示 IC 为 ST7796U */
    {
        lcd_st7796_init();
        Bsp_Lcd_Fill(0x0000U); /* 清成黑色，证明整屏可控 */

        HAL_GPIO_WritePin(LCD_BL_PORT, LCD_BL_PIN, GPIO_PIN_SET);
        Printf("lcd st7796 init done %ux%u", (unsigned)LCD_W, (unsigned)LCD_H);
        return 1U;
    }

    Printf("lcd id UNKNOWN (0x%04X), not initialised", (unsigned)g_lcd_id); /* 不认识就不动，避免乱写 */
    return 0U;
}

void Bsp_Lcd_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1)
{
    lcd_wr_cmd(0x2AU); /* CASET：列地址窗口 */
    lcd_wr_data(x0 >> 8);
    lcd_wr_data(x0 & 0xFFU);
    lcd_wr_data(x1 >> 8);
    lcd_wr_data(x1 & 0xFFU);

    lcd_wr_cmd(0x2BU); /* RASET：行地址窗口 */
    lcd_wr_data(y0 >> 8);
    lcd_wr_data(y0 & 0xFFU);
    lcd_wr_data(y1 >> 8);
    lcd_wr_data(y1 & 0xFFU);

    lcd_wr_cmd(0x2CU); /* RAMWR：接下来写的就是像素数据 */
}

void Bsp_Lcd_WritePixels(const uint16_t *buf, uint32_t count)
{
    uint32_t i;

    for (i = 0U; i < count; i++) /* 16 位并口逐像素写；F407 的 FSMC 不做 DMA 搬运 */
    {
        LCD_DATA = buf[i];
    }
}

void Bsp_Lcd_Fill(uint16_t color)
{
    uint32_t i;

    Bsp_Lcd_SetWindow(0U, 0U, (uint16_t)(LCD_W - 1U), (uint16_t)(LCD_H - 1U));
    for (i = 0U; i < ((uint32_t)LCD_W * LCD_H); i++)
    {
        LCD_DATA = color;
    }
}

void Bsp_Lcd_DrawPoint(uint16_t x, uint16_t y, uint16_t color)
{
    Bsp_Lcd_SetWindow(x, y, x, y); /* 单点窗口 */
    LCD_DATA = color;
}

void Bsp_Lcd_Flush(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *buf)
{
    /* LVGL 传进来的是一块 w*h 的连续像素，显示区域从 (x, y) 开始。
     * 步骤只有两步：先把这块矩形设成写窗口，再连续灌像素。 */
    Bsp_Lcd_SetWindow((uint16_t)x,            /* 窗口左上角 X */
                      (uint16_t)y,            /* 窗口左上角 Y */
                      (uint16_t)(x + w - 1),  /* 窗口右下角 X：起点 + 宽度 - 1 */
                      (uint16_t)(y + h - 1)); /* 窗口右下角 Y：起点 + 高度 - 1 */

    Bsp_Lcd_WritePixels(buf, (uint32_t)w * (uint32_t)h); /* 逐像素写，FSMC 自动递增地址 */
}
