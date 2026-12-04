"""Run actual firmware functions with deterministic host HAL/RTOS substitutes.

python scripts/test_measurement_flow.py [--node PATH] [--cc gcc]
No firmware is edited. Outputs and source hashes: build/measurement-tests.
This is not electrical, interrupt-scheduling, or full gateway task validation.
"""
from pathlib import Path
import argparse
import hashlib
import json
import re
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[1]


def function(text, name):
    masked = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                    lambda m: ''.join('\n' if c == '\n' else ' ' for c in m[0]), text, flags=re.S)
    m = re.search(r'^\s*(?:static\s+)?[\w*]+\s+' + re.escape(name) + r'\s*\([^;{}]*\)\s*\{', masked, re.M)
    if not m:
        raise ValueError('Missing function: ' + name)
    depth, end = 1, m.end()
    while depth and end < len(masked):
        depth += (masked[end] == '{') - (masked[end] == '}')
        end += 1
    if depth:
        raise ValueError('Unbalanced function: ' + name)
    return text[m.start():end] + '\n'


def types(text):
    # Brace matching, not regex: node_state_t nests an anonymous union/struct, which
    # made a lazy '.*?}\s*\w+\s*;' stop at the inner member and emit a truncated typedef.
    found = []
    for m in re.finditer(r'typedef\s+(?:struct|enum)\s*\{', text):
        depth, i = 0, m.end() - 1
        while i < len(text):
            if text[i] == '{':
                depth += 1
            elif text[i] == '}':
                depth -= 1
                if depth == 0:
                    break
            i += 1
        else:
            raise ValueError('Unbalanced typedef near offset ' + str(m.start()))
        found.append(text[m.start():text.index(';', i) + 1])
    return '\n'.join(found)


BASE = r'''
#include <stdint.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <setjmp.h>
typedef void *QueueHandle_t;
typedef void *SemaphoreHandle_t;
typedef void *StreamBufferHandle_t;
typedef void *osMessageQueueId_t;
typedef int BaseType_t;
typedef uint32_t TickType_t;
typedef enum {HAL_OK=0,HAL_ERROR=1,HAL_BUSY=2} HAL_StatusTypeDef;
typedef struct {uint32_t StdId,ExtId,IDE,RTR,DLC,TransmitGlobalTime;} CAN_RxHeaderTypeDef;
typedef CAN_RxHeaderTypeDef CAN_TxHeaderTypeDef;
typedef struct {int dummy;} CAN_HandleTypeDef;
typedef struct {int Instance;uint32_t ErrorCode;} UART_HandleTypeDef;
#define pdPASS 1
#define pdFALSE 0
#define pdMS_TO_TICKS(x) (x)
#define portMAX_DELAY UINT32_MAX
#define CAN_ID_STD 0
#define CAN_RTR_DATA 0
#define CAN_RX_BUF_SIZE 32
#define CAN_CMD_SET_LED 0xF1
#define CAN_CMD_GET_NODE_INFO 0x01
#define CAN_CMD_SET_SAMPLE_PERIOD 0x10
#define ACK_CAN_ID 0x11
#define TEMP_HUMI_CAN_ID 0x201
#define USART2 2
#define MODBUS_TX_MODE 1
#define MODBUS_RX_MODE 0
#define GPIO_PIN_SET 1
#define GPIO_PIN_RESET 0
#define RS485_RE_GPIO_Port 0
#define RS485_RE_Pin 0
#define CHECK(x) do {if(!(x)){fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#x);exit(1);}}while(0)
'''

RUNTIME = r'''
static jmp_buf escape_task;
static uint32_t now_ms, stop_ms;
static unsigned sends, publishes, restore_calls, rx_starts, led_calls, critical;
static int scenario, tx_mode, abort_fail, reset_fail, rx_fail, inject_on_restart;
static uint8_t bytes[64];
static size_t byte_count, byte_pos;
static sensor_sample_t saved_sample;
static char logs[16384];
static size_t log_len;
static uint8_t *rx_target;
static Can_Rx_t incoming;
static int delivered;
static uint8_t wire[8];
static unsigned wire_id;
UART_HandleTypeDef huart2={USART2,0};
static int can_token;
static QueueHandle_t g_can_queue=&can_token;
static last_can_cmd_t last_cmd;
volatile uint16_t g_modbus_period = 3000U;
volatile uint32_t g_can_cmd_execute_count;
void HAL_UART_ErrorCallback(UART_HandleTypeDef *);
uint16_t Modbus_Crc16(const uint8_t *,uint16_t);
void Set_Modbus_Mode(uint8_t);
uint32_t HAL_GetTick(void){return now_ms;}
static void advance(uint32_t n){now_ms+=n;if(now_ms>=stop_ms)longjmp(escape_task,1);}
void vTaskDelay(uint32_t n){advance(n);}
void enter(void){critical++;}
void leave(void){CHECK(critical);critical--;}
#define portENTER_CRITICAL() enter()
#define portEXIT_CRITICAL() leave()
#define portYIELD_FROM_ISR(x) ((void)(x))
bool Printf(const char *fmt,...){va_list a;va_start(a,fmt);int n=vsnprintf(logs+log_len,sizeof(logs)-log_len,fmt,a);va_end(a);if(n>0)log_len+=(size_t)n;CHECK(log_len<sizeof(logs));return true;}
void HAL_GPIO_WritePin(int p,int pin,int value){(void)p;(void)pin;tx_mode=value;}
BaseType_t xSemaphoreTake(SemaphoreHandle_t s,uint32_t ticks){(void)s;(void)ticks;return pdPASS;}
BaseType_t xSemaphoreGive(SemaphoreHandle_t s){(void)s;return pdPASS;}
void App_Error_Handler(uint32_t code){fprintf(stderr,"unexpected App_Error_Handler %u\n",code);exit(1);}
SemaphoreHandle_t xSemaphoreCreateBinary(void){return (void *)1;}
StreamBufferHandle_t xStreamBufferCreate(size_t n,size_t trigger){(void)n;(void)trigger;return (void *)2;}
HAL_StatusTypeDef HAL_UART_Receive_IT(UART_HandleTypeDef *h,uint8_t *d,uint16_t n){(void)h;CHECK(n==1);rx_target=d;rx_starts++;if(inject_on_restart){inject_on_restart=0;HAL_UART_ErrorCallback(&huart2);}return rx_fail?HAL_ERROR:HAL_OK;}
HAL_StatusTypeDef HAL_UART_AbortReceive_IT(UART_HandleTypeDef *h){(void)h;restore_calls++;return abort_fail?HAL_ERROR:HAL_OK;}
#define __HAL_UART_CLEAR_OREFLAG(h) ((void)(h))
BaseType_t xStreamBufferReset(StreamBufferHandle_t s){(void)s;if(reset_fail)return 0;byte_count=byte_pos=0;return pdPASS;}
size_t xStreamBufferSendFromISR(StreamBufferHandle_t s,const void *p,size_t n,BaseType_t *wake){(void)s;(void)wake;CHECK(n==1);if(byte_count==sizeof(bytes))return 0;bytes[byte_count++]=*(const uint8_t *)p;return 1;}
size_t xStreamBufferReceive(StreamBufferHandle_t s,void *p,size_t n,TickType_t wait){(void)s;CHECK(n==1);CHECK(critical==0);if(byte_pos<byte_count){advance(1);*(uint8_t *)p=bytes[byte_pos++];return 1;}advance(wait);return 0;}
BaseType_t xQueueReceive(QueueHandle_t q,void *p,uint32_t wait){(void)wait;CHECK(q==g_can_queue);if(delivered)longjmp(escape_task,1);*(Can_Rx_t *)p=incoming;delivered=1;return pdPASS;}
void LED_ON(void){led_calls++;}
void LED_OFF(void){led_calls++;}
/* 样本在采集后立即以 0x201 发出，网关侧按帧内容还原，用于断言温湿度与序号。 */
void Bsp_Can_Send(uint8_t *d,uint32_t id,uint8_t dlc){
 CHECK(dlc==8);memcpy(wire,d,8);wire_id=(unsigned)id;
 if((unsigned)id==TEMP_HUMI_CAN_ID){
  saved_sample.sample_seq=(uint16_t)(d[0]|(d[1]<<8));
  saved_sample.measurement.humidity_dRH=(uint16_t)(d[2]|(d[3]<<8));
  saved_sample.measurement.temperature_dC=(int16_t)(uint16_t)(d[4]|(d[5]<<8));
  saved_sample.sampled_at_ms=now_ms;publishes++;
 }
}
HAL_StatusTypeDef HAL_UART_Transmit_IT(UART_HandleTypeDef *h,const uint8_t *d,uint16_t n){
 (void)h;CHECK(n==8);CHECK(d[0]==1&&d[1]==3&&d[2]==3&&d[3]==0&&d[4]==0&&d[5]==2);
 CHECK(Modbus_Crc16(d,6)==((uint16_t)d[6]|((uint16_t)d[7]<<8)));sends++;
 byte_pos=byte_count=0;
 if(scenario==6)return HAL_ERROR;
 /* scenario 11: 首笔回 20 字节连续数据，验证超长垃圾被帧长分支截断。
    len 在到达 9 时即被 `if (len == 9)` 无条件复位，因此不可能增长到 16。 */
 if(scenario==11&&sends==1){
  for(size_t i=0;i<20;i++)bytes[i]=0xA5;
  byte_count=20;Set_Modbus_Mode(MODBUS_RX_MODE);return HAL_OK;
 }
 if(scenario!=1 && !(scenario==9&&sends>1) && !(scenario==10&&sends==2)){
  uint8_t r[9]={1,3,4,0,253,2,89,0,0};size_t count=9;
  if(scenario==2){r[1]=0x83;r[2]=2;count=5;}
  if(scenario==4){r[5]=3;r[6]=233;}
  if(scenario==7){r[3]=0xFF;r[4]=0xF4;}
  uint16_t crc=Modbus_Crc16(r,(uint16_t)(count-2));r[count-2]=(uint8_t)crc;r[count-1]=(uint8_t)(crc>>8);
  if(scenario==3)r[count-1]^=1;
  if(scenario==5)count=4;
  memcpy(bytes,r,count);byte_count=count;
 }
 Set_Modbus_Mode(MODBUS_RX_MODE);return HAL_OK;
}
void gw_pack(uint8_t,uint16_t,uint16_t,uint8_t *);
int gw_ack(uint8_t *,uint16_t *,uint16_t *);
'''

MAIN = r'''
int main(int argc,char **argv){
 CHECK(argc==2);scenario=atoi(argv[1]);stop_ms=scenario==9?13500:(scenario==10?9500:6500);
 Bsp_Modbus_Init();CHECK(rx_starts==1);
 if(scenario==8){
  huart2.ErrorCode=8;HAL_UART_ErrorCallback(&huart2);CHECK(Modbus_Get_Restore_Flag()==1);CHECK(Modbus_Get_Restore_Flag()==0);
  abort_fail=1;CHECK(!Modbus_Restore_Uart_Rx());CHECK(Modbus_Get_Restore_Flag()==1);abort_fail=0;
  reset_fail=1;CHECK(!Modbus_Restore_Uart_Rx());CHECK(Modbus_Get_Restore_Flag()==1);reset_fail=0;
  rx_fail=1;CHECK(!Modbus_Restore_Uart_Rx());CHECK(Modbus_Get_Restore_Flag()==1);rx_fail=0;
  CHECK(Modbus_Restore_Uart_Rx());CHECK(Modbus_Get_Restore_Flag()==0);
  inject_on_restart=1;CHECK(Modbus_Restore_Uart_Rx());CHECK(Modbus_Get_Restore_Flag()==1);
  CHECK(Modbus_Restore_Uart_Rx());
  byte_count=byte_pos=0;*rx_target=0xA5;HAL_UART_RxCpltCallback(&huart2);CHECK(byte_count==1&&bytes[0]==0xA5);
  rx_fail=1;*rx_target=0x5A;HAL_UART_RxCpltCallback(&huart2);CHECK(Modbus_Get_Restore_Flag()==1);rx_fail=0;
  byte_count=byte_pos=0;HAL_UART_ErrorCallback(&huart2);
 }
 if(!setjmp(escape_task))Modbus_Task(NULL);
 CHECK(critical==0);CHECK(sends==(scenario==9?4U:(scenario==10?3U:2U)));
 if(scenario==0||scenario==7||scenario==8||scenario==9||scenario==10||scenario==11){
  /* 9 与 11 只在前半程成功一次；11 的第二次是溢出被丢弃后的正常恢复。 */
  CHECK(publishes==((scenario==9||scenario==11)?1U:2U));
  CHECK(saved_sample.measurement.humidity_dRH==601);
  CHECK(saved_sample.measurement.temperature_dC==(scenario==7?-12:253));
  CHECK(saved_sample.sample_seq==((scenario==9||scenario==11)?0U:1U));
 }
 else CHECK(publishes==0);
 if(scenario==1||scenario==5)CHECK(strstr(logs,"response timeout"));
 if(scenario==2)CHECK(strstr(logs,"code=0x02")&&!strstr(logs,"response timeout"));
 if(scenario==3)CHECK(strstr(logs,"response crc fail"));
 if(scenario==4)CHECK(strstr(logs,"humidity out of range"));
 if(scenario==6)CHECK(strstr(logs,"send failed"));
 /* 20 字节超长垃圾在 len==9 处被帧长分支拦下，按 CRC 错丢弃，
    既不会读到 9 字节之外，也不会拖到 500 ms 超时；下一笔请求照常恢复。 */
 if(scenario==11)CHECK(strstr(logs,"response crc fail")&&!strstr(logs,"response timeout"));
 stop_ms=now_ms+100;
 uint16_t seq=0,ackval=0;
 /* 0x10 set sample period: node applies it and echoes the effective value. */
 memset(&incoming,0,sizeof(incoming));incoming.header.StdId=1;incoming.header.DLC=8;
 gw_pack(0x10,0x1234,2000,incoming.data);delivered=0;
 CHECK(incoming.data[0]==0x10&&incoming.data[1]==0x34&&incoming.data[2]==0x12&&incoming.data[6]==0xD0&&incoming.data[7]==0x07);
 if(!setjmp(escape_task))Can_Task(NULL);
 CHECK(wire_id==0x11&&gw_ack(wire,&seq,&ackval)&&seq==0x1234&&ackval==2000);
 CHECK(g_modbus_period==2000);
 /* 0x01 node info: reports the period currently in effect. */
 stop_ms=now_ms+100;delivered=0;
 gw_pack(0x01,0x1235,0,incoming.data);
 if(!setjmp(escape_task))Can_Task(NULL);
 CHECK(wire_id==0x11&&gw_ack(wire,&seq,&ackval)&&seq==0x1235&&ackval==2000);
 /* out-of-range period is rejected and leaves the current value untouched. */
 stop_ms=now_ms+100;delivered=0;
 gw_pack(0x10,0x1236,5000,incoming.data);
 if(!setjmp(escape_task))Can_Task(NULL);
 CHECK(wire_id==0x11&&!gw_ack(wire,&seq,&ackval)&&seq==0x1236&&g_modbus_period==2000);
 printf("PASS scenario=%d requests=%u samples=%u\n",scenario,sends,publishes);return 0;
}
'''


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--node', type=Path, default=ROOT / "nodes" / "STM32F103ZET6_TempHumidity")
    parser.add_argument('--cc', default='gcc')
    args = parser.parse_args()
    cc = shutil.which(args.cc)
    if not cc or 'arm-none-eabi' in cc.lower():
        parser.error('Native GCC required')
    paths = [args.node / 'App/Src/app.c', args.node / 'App/Src/Bsp_Modbus.c',
             args.node / 'App/Src/Bsp_Can.c', args.node / 'App/Inc/Bsp_Modbus.h',
             args.node / 'App/Inc/Bsp_Can.h', ROOT / 'App/Src/can_proto.c', ROOT / 'App/Inc/bsp_can.h']
    app, mb, can, mh, ch, gw, gh = [p.read_text(encoding='utf-8-sig') for p in paths]
    # Keep firmware declarations, function bodies and typedefs verbatim.
    mb_globals = mb[mb.index('SemaphoreHandle_t g_modbus_send_s;'):mb.index('uint16_t Modbus_Crc16')]
    node = BASE + types(mh) + types(ch) + RUNTIME + mb_globals
    for name in ['Modbus_Crc16', 'Set_Modbus_Mode', 'Bsp_Modbus_Init',
                 'ModbusRtu_ReadHoldingRegisters', 'HAL_UART_RxCpltCallback',
                 'HAL_UART_ErrorCallback', 'Modbus_Restore_Uart_Rx', 'Modbus_Get_Restore_Flag']:
        node += function(mb, name)
    for name in ['On_Cmd', 'Ack_Pack', 'Temp_Humi_Pack']:
        node += function(can, name)
    node += function(app, 'Send_Ack') + function(app, 'Modbus_Task') + function(app, 'Can_Task') + MAIN
    # The gateway pulls CAN_CMD_t from the real header, so drop the colliding stub macros.
    gateway = BASE
    for macro in ['#define CAN_CMD_SET_LED 0xF1\n', '#define CAN_CMD_GET_NODE_INFO 0x01\n',
                  '#define CAN_CMD_SET_SAMPLE_PERIOD 0x10\n']:
        gateway = gateway.replace(macro, '')
    gateway += types(gh)
    for name in ['Can_Cmd_Pack', 'On_Ack']:
        gateway += function(gw, name)
    gateway += r'''
void gw_pack(uint8_t op,uint16_t seq,uint16_t value,uint8_t *d){can_cmd_t c={0};c.cmd=(CAN_CMD_t)op;c.cmd_seq=seq;c.value=value;Can_Cmd_Pack(c,d);}
int gw_ack(uint8_t *d,uint16_t *seq,uint16_t *val){can_ack_t a={0};if(!On_Ack(d,&a))return 0;*seq=a.cmd_seq;*val=a.value;return a.result==0x01;}
'''
    out = ROOT / 'build/measurement-tests'
    out.mkdir(parents=True, exist_ok=True)
    files = [out / 'node_actual.c', out / 'gateway_actual.c']
    for p, text in zip(files, [node, gateway]):
        p.write_text(text, encoding='utf-8')
    exe = out / 'test_measurement.exe'
    build = subprocess.run([cc, '-std=c11', '-Wall', '-Wextra', '-Wno-unused-parameter',
                            *map(str, files), '-o', str(exe)], capture_output=True, text=True)
    (out / 'compile.log').write_text(build.stdout + build.stderr, encoding='utf-8')
    if build.returncode:
        print(build.stderr)
        return 1
    names = ['normal', 'no_response', 'exception', 'bad_crc', 'humidity_range',
             'partial_frame', 'tx_start_failure', 'negative_temperature_wire', 'uart_recovery',
             'disconnect_retains_then_expires', 'timeout_then_sampling_recovers', 'overlong_frame_bounded']
    results = []
    for i, name in enumerate(names):
        run = subprocess.run([str(exe), str(i)], capture_output=True, text=True, timeout=10)
        results.append(dict(name=name, exit_code=run.returncode, stdout=run.stdout, stderr=run.stderr))
        print(('PASS' if run.returncode == 0 else 'FAIL') + ': ' + name)
        if run.returncode:
            print(run.stderr)
    report = dict(scope='Actual extracted F103 tasks/drivers and F407 wire codecs; mock HAL/RTOS; not full gateway task or hardware validation',
                  compiler=cc, sources={str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in paths}, results=results)
    (out / 'report.json').write_text(json.dumps(report, ensure_ascii=False, indent=2), encoding='utf-8')
    return int(any(r['exit_code'] for r in results))


if __name__ == '__main__':
    sys.exit(main())
