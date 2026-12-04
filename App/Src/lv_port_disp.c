#include "lv_port_disp.h"
#include "bsp_lcd.h"
#include "bsp_uart1.h"
#include "lvgl.h"
#include <stdbool.h>

/* 缓冲区行数：一块缓冲 = LCD_W × 40 行（竖屏 320×40 = 12,800 像素 = 25 KB）
 * 为什么是 40：一块覆盖屏幕 1/12，分 12 次刷完一屏；行数越多帧率越高但占的空间越多 */
#define LV_DISP_BUF_ROWS 20

/* 画布缓冲：必须是 static —— LVGL 会长期持有这个指针，用局部数组会变野指针。
 *
 * ★ 为什么用 uint16_t 而不是 lv_color_t：
 *   LVGL 9 的 lv_color_t 是 24 位结构体（r/g/b 各 1 字节 = 3 字节/像素），
 *   在 16 位屏上会白占 1/3 空间（19200 像素 × 3 = 57.6 KB，而实际只需要 38.4 KB）。
 *   屏幕是 RGB565，逐像素就是 16 位，直接 uint16_t 既省空间又和 Bsp_Lcd_Flush 的类型一致。
 *
 * ★ 为什么放 CCM（0x10000000）：
 *   ① CCM 有 64 KB 完全空闲，SRAM1 只剩约 62 KB —— 放这里等于白赚 37.5 KB；
 *   ② 刷屏是 CPU 逐像素写 FSMC、不走 DMA，而 CCM 恰好"只能 CPU 访问"，条件正好吻合。
 *   段名 .CCM 由 Linker/flash.sct 的 RW_IRAM2 接住（该文件由 sync_projects.py 生成）。 */
static uint16_t s_buf[LCD_W * LV_DISP_BUF_ROWS] __attribute__((aligned(4)));

static lv_display_t *s_disp;
static bool s_first_flush_started;
static bool s_first_flush_finished;

static void disp_flush(lv_display_t *disp, const lv_area_t *area, uint8_t *px_map)
{
    if (!s_first_flush_started)
    {
        s_first_flush_started = true;
        Printf("lvgl first flush start x=%ld y=%ld w=%ld h=%ld\r\n",
               (long)area->x1, (long)area->y1,
               (long)(area->x2 - area->x1 + 1),
               (long)(area->y2 - area->y1 + 1));
    }
    Bsp_Lcd_Flush(area->x1, area->y1, area->x2 - area->x1 + 1, area->y2 - area->y1 + 1, (const uint16_t *)px_map);
    if (!s_first_flush_finished)
    {
        s_first_flush_finished = true;
        Printf("lvgl first flush done\r\n");
    }

    /* ★ 必须告诉 LVGL"这块刷完了"。
     * 少了这句的后果：LVGL 认为缓冲还在被使用，于是**只刷第一块就永远停下**，
     * 现象就是屏幕上只有顶部一条颜色带、其余是旧画面残留（2026-10-25 真实踩到）。
     * 即使我们是同步刷（CPU 逐像素写 FSMC），也必须调它 —— 它同时也是
     * "可以复用这块缓冲继续画下一块"的信号，不只是给 DMA 用的。 */
    lv_display_flush_ready(disp);
}

void Lv_Port_Disp_Init(void)
{
    /* ① 建 display：告诉 LVGL 屏幕尺寸（像素，不是毫米） */
    s_disp = lv_display_create((int32_t)LCD_W, (int32_t)LCD_H);
    /* ② 给画布：缓冲、像素数、模式 */
    lv_display_set_buffers(s_disp, s_buf, NULL, (uint32_t)sizeof(s_buf), LV_DISPLAY_RENDER_MODE_PARTIAL);
    /* ③ 注册 flush 回调 */
    lv_display_set_flush_cb(s_disp, disp_flush);

    /* ④ 打日志（不带这句你根本不知道有没有跑起来） */
    Printf("lvgl disp %ux%u buf=%u rows (%u KB)",
           (unsigned)LCD_W, (unsigned)LCD_H, (unsigned)LV_DISP_BUF_ROWS,
           (unsigned)(sizeof(s_buf) / 1024U));
}
