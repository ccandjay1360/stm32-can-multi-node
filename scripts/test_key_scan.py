"""Host regression tests for Bsp_Key_Scan() in App/Src/bsp_key.c; no firmware edits.

Run: python scripts/test_key_scan.py
Requires a native GCC (not arm-none-eabi-gcc). Generated C/exe stay in build/key-tests.
Time and pin levels are injected, so the test covers the click/double-click state
machine only: not contact bounce in hardware, not task scheduling jitter.
"""
from pathlib import Path
import argparse
import json
import re
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def extract_function(source, name):
    masked = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                    lambda m: ''.join('\n' if c == '\n' else ' ' for c in m.group()),
                    source, flags=re.S)
    match = re.search(r'^\s*(?:static\s+)?(?:bool|void|uint8_t|int8_t)\s+' +
                      re.escape(name) + r'\s*\([^;{}]*\)\s*\{', masked, re.M)
    if not match:
        raise ValueError(f'Function definition not found: {name}')
    depth = 1
    pos = match.end()
    while depth and pos < len(masked):
        depth += (masked[pos] == '{') - (masked[pos] == '}')
        pos += 1
    if depth:
        raise ValueError(f'Unbalanced function: {name}')
    return source[match.start():pos] + '\n'


def extract_macros(source, names):
    """从固件源码取阈值宏，避免测试与实现各写一套数值而漂移。"""
    found = []
    for name in names:
        match = re.search(r'^[ \t]*#define[ \t]+' + re.escape(name) + r'[ \t]+[^\n]*$',
                          source, re.M)
        if not match:
            raise ValueError(f'Macro not found: {name}')
        found.append(match.group(0).strip())
    return '\n'.join(found) + '\n'


PRELUDE = r"""
#include <stdint.h>
#include <stdio.h>

typedef struct { uint32_t dummy; } GPIO_TypeDef;
static GPIO_TypeDef host_gpioe;
#define GPIOE (&host_gpioe)
#define GPIO_PIN_2 0x0004U
#define GPIO_PIN_3 0x0008U
#define GPIO_PIN_4 0x0010U
#define GPIO_PIN_RESET 0U
#define GPIO_PIN_SET   1U

static uint32_t host_now = 1000U;
static uint8_t  host_pressed[3];

uint32_t HAL_GetTick(void) { return host_now; }

int HAL_GPIO_ReadPin(GPIO_TypeDef *port, uint16_t pin)
{
    int index = (pin == GPIO_PIN_4) ? 0 : ((pin == GPIO_PIN_3) ? 1 : 2);
    (void)port;
    /* 按下为低电平，与上拉输入一致 */
    return host_pressed[index] ? GPIO_PIN_RESET : GPIO_PIN_SET;
}
"""

HARNESS = r"""
static int events[64];
static int event_count;
static unsigned checks;
static unsigned failures;

#define CHECK(cond) do { \
    checks++; \
    if (!(cond)) { failures++; printf("FAIL line %d: %s\n", __LINE__, #cond); } \
} while (0)

static void reset_trace(void) { event_count = 0; }

static void run_ms(uint32_t ms)
{
    for (uint32_t elapsed = 0; elapsed < ms; elapsed += 10U)
    {
        host_now += 10U;
        int8_t event = Bsp_Key_Scan();
        if (event >= 0 && event_count < (int)(sizeof(events)/sizeof(events[0])))
        {
            events[event_count++] = (int)event;
        }
    }
}

/* 稳定按下：切换电平后等待消抖（4 次扫描 = 40 ms）再加剩余时长 */
static void press(int key, uint32_t hold_ms)
{
    host_pressed[key] = 1U;
    run_ms(hold_ms);
}

static void release(int key, uint32_t gap_ms)
{
    host_pressed[key] = 0U;
    run_ms(gap_ms);
}

int main(void)
{
    /* 1. 空闲不上报 */
    reset_trace();
    run_ms(1000);
    CHECK(event_count == 0);

    /* 2. 三键单击：按下 60 ms、松开后等窗口超时，各产生一次单击事件 */
    for (int key = 0; key < 3; key++)
    {
        reset_trace();
        press(key, 60);          /* 60 ms 内完成消抖，仍在窗口内 */
        release(key, 600);       /* 覆盖 400 ms 窗口 + 保护间隔 */
        CHECK(event_count == 1);
        CHECK(events[0] == key);
    }

    /* 3. 三键双击：两次按下间隔 150 ms，只产生一次双击事件 */
    for (int key = 0; key < 3; key++)
    {
        reset_trace();
        press(key, 60);
        release(key, 90);        /* 首次按下到第二次按下约 150 ms < 400 ms */
        press(key, 60);
        release(key, 700);       /* 双击后不应再补发单击 */
        CHECK(event_count == 1);
        CHECK(events[0] == 100 + key);
    }

    /* 4. 触点抖动：按下过程中电平反复跳变，只允许一次事件 */
    reset_trace();
    host_pressed[0] = 1U; run_ms(30);
    host_pressed[0] = 0U; run_ms(10);
    host_pressed[0] = 1U; run_ms(20);
    host_pressed[0] = 0U; run_ms(10);
    host_pressed[0] = 1U; run_ms(60);
    release(0, 700);
    CHECK(event_count == 1);
    CHECK(events[0] == 0);

    /* 5. 按住不放：400 ms 时判单击，松开后不得再次上报 */
    reset_trace();
    press(1, 2000);
    release(1, 700);
    CHECK(event_count == 1);
    CHECK(events[0] == 1);

    /* 6. 事件保护间隔：单击确认后 100 ms 内再按，应被丢弃 */
    reset_trace();
    press(2, 60);
    release(2, 400);             /* 400 ms 处产生单击事件 */
    CHECK(event_count == 1);
    press(2, 60);                /* 距上次事件约 100 ms < 250 ms，被保护间隔丢弃 */
    release(2, 700);
    CHECK(event_count == 1);

    /* 7. 间隔超过保护窗口后应恢复正常（保护间隔不是永久锁死） */
    reset_trace();
    press(2, 60);
    release(2, 700);             /* 距上次事件 700 ms，可正常识别 */
    CHECK(event_count == 1);
    CHECK(events[0] == 2);

    /* 8. 两键交替：各自独立计时，互不吞并 */
    reset_trace();
    press(0, 60);
    release(0, 200);
    press(1, 60);                /* 此时 KEY0 仍在等待窗口，KEY1 独立 */
    release(1, 900);
    CHECK(event_count == 2);
    CHECK(events[0] == 1 || events[0] == 0);
    CHECK((events[0] == 0 && events[1] == 1) || (events[0] == 1 && events[1] == 0));

    if (failures == 0)
    {
        printf("PASS: %u assertions; single click, double click, bounce, hold, guard, multi-key.\n", checks);
        return 0;
    }
    printf("FAIL: %u/%u assertions failed.\n", failures, checks);
    return 1;
}
"""


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument('--cc', default='gcc')
    args = parser.parse_args()

    compiler = args.cc
    if sys.platform.startswith('win') and compiler == 'gcc':
        compiler = 'gcc'

    source_path = ROOT / 'App' / 'Src' / 'bsp_key.c'
    source = source_path.read_text(encoding='utf-8')
    scan = extract_function(source, 'Bsp_Key_Scan')
    macros = extract_macros(source, ['KEY_SCAN_MS', 'KEY_DEBOUNCE_CNT',
                                     'KEY_DOUBLE_MS', 'KEY_GUARD_MS'])

    out_dir = ROOT / 'build' / 'key-tests'
    out_dir.mkdir(parents=True, exist_ok=True)
    c_file = out_dir / 'key_test.c'
    exe = out_dir / ('key_test.exe' if sys.platform.startswith('win') else 'key_test')
    c_file.write_text(PRELUDE + '\n' + macros + '\n' + scan + '\n' + HARNESS, encoding='utf-8')

    try:
        subprocess.run([compiler, '-std=c99', '-Wall', '-Wextra',
                        str(c_file), '-o', str(exe)], check=True)
        completed = subprocess.run([str(exe)], text=True, capture_output=True, timeout=30)
    except (OSError, subprocess.CalledProcessError) as exc:
        print(f'Host build failed: {exc}')
        return 2

    print(completed.stdout.strip())
    if completed.stderr.strip():
        print(completed.stderr.strip())
    return completed.returncode


if __name__ == '__main__':
    sys.exit(main())
