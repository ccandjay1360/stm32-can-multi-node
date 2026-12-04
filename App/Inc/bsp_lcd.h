#ifndef APP_BSP_LCD_H
#define APP_BSP_LCD_H

#include "app.h" /* 带出 uint8_t / uint16_t / uint32_t 这些公共类型 */

/* ── 屏幕参数（来自 MyESP32S3_LVGL 工程实测，不是猜的）─────────────
 * 驱动 IC : ST7796U（用户确认；触摸 IC 为 FT6336U，二者独立）
 * 原生    : 320x480 竖屏；本工程**直接用竖屏**（2026-10-25 按用户要求改）
 * 像素格式: RGB565（16 bit），颜色元素顺序 BGR（红蓝要对调）
 * 反色    : 关（ESP32 工程 BSP_LCD_INVERT_COLOR = 0）
 * ─────────────────────────────────────────────────────────────── */

#define LCD_W 320U /* 竖屏宽 */
#define LCD_H 480U /* 竖屏高 */

/* FSMC 片选/地址线对应的基址计算（正点原子 lcd.h:139 的公式）：
 * NE4 基址 0x6C000000，RS 接 A6 → 数据地址 = 基址 + (1<<6)*2 - 2 */
#define LCD_BASE_ADDR 0x6C000000UL       /* NE4 基址，RS=0 → 写命令 */
#define LCD_CMD_ADDR  (LCD_BASE_ADDR + 0U)         /* 命令：RS=0 */
#define LCD_DATA_ADDR (LCD_BASE_ADDR + 0x80UL)     /* 数据：A6=1，偏移 = (1<<6)*2 = 0x80（16 位总线每次访问前进 2 字节） */

/* 读到的 ID（Bsp_Lcd_Init 里填） */
extern uint16_t g_lcd_id;

/* 初始化：FSMC 时序 + 背光 + 读 ID + 按 ID 走初始化序列。
 * 返回 1 = 成功识别并初始化，0 = ID 不认识（会打日志，不会死机）。 */
uint8_t Bsp_Lcd_Init(void);

/* 读一次 LCD 的 ID（本屏 ST7796U 读得 0x7796）。 */
uint16_t Bsp_Lcd_ReadId(void);

/* 用指定 RGB565 颜色填充整个屏幕 */
void Bsp_Lcd_Fill(uint16_t color);

/* 在 (x, y) 画一个点 */
void Bsp_Lcd_DrawPoint(uint16_t x, uint16_t y, uint16_t color);

/* 设定一块矩形写窗口（LVGL 的 flush 回调要用）：
 * 设完之后连续写像素就会自动按窗口顺序填充。 */
void Bsp_Lcd_SetWindow(uint16_t x0, uint16_t y0, uint16_t x1, uint16_t y1);

/* 往当前窗口连续写 count 个 RGB565 像素（LVGL flush 的主通道） */
void Bsp_Lcd_WritePixels(const uint16_t *buf, uint32_t count);

/* LVGL 的刷新回调：把 buf 里的 w*h 个像素送到屏幕的 (x, y) 起点。
 * 接口签名就是 LVGL 9 的 lv_display_flush_cb_t，移植时直接把它交给 lv_display_set_flush_cb()。
 * 前两个参数用 int32_t 是为了与 LVGL 的类型完全对齐，避免函数指针类型警告。 */
void Bsp_Lcd_Flush(int32_t x, int32_t y, int32_t w, int32_t h, const uint16_t *buf);

#endif
