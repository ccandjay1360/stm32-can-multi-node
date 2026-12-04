"""Host regression tests against actual F103/F407 C functions; no firmware edits.

Run: python scripts/test_can_protocol.py
Requires a native GCC (not arm-none-eabi-gcc). Generated C/exe stay in build/host-tests.
Mocks cover LED writes and HAL mailbox submission, not interrupts or CAN timing.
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


def extract_function(source, name):
    # Match a definition, then count braces after removing comments/string bodies.
    masked = re.sub(r'//[^\n]*|/\*.*?\*/|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'',
                    lambda m: ''.join('\n' if c == '\n' else ' ' for c in m.group()),
                    source, flags=re.S)
    match = re.search(r'^\s*(?:static\s+)?(?:bool|void|uint8_t)\s+' +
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


STUB_CAN = r"""
#ifndef HOST_CAN_H
#define HOST_CAN_H
#include <stdint.h>
typedef struct { uint32_t StdId, ExtId, IDE, RTR, DLC, TransmitGlobalTime; } CAN_TxHeaderTypeDef;
typedef CAN_TxHeaderTypeDef CAN_RxHeaderTypeDef;
typedef struct { uint32_t unused; } CAN_HandleTypeDef;
typedef enum { HAL_OK=0, HAL_ERROR=1, HAL_BUSY=2, HAL_TIMEOUT=3 } HAL_StatusTypeDef;
#define CAN_ID_STD 0U
#define CAN_RTR_DATA 0U
extern CAN_HandleTypeDef hcan;
HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *, const CAN_TxHeaderTypeDef *, uint8_t *, uint32_t *);
#endif
"""

HARNESS = r"""
#include <stdio.h>
#include <string.h>
#include "Bsp_Can.h"
extern volatile uint32_t g_can_tx_fail_count, g_can_cmd_execute_count;
extern volatile uint16_t g_modbus_period;
void host_pack(uint8_t, uint16_t, uint16_t, uint8_t *);
int host_ack(uint8_t *, uint8_t *, uint16_t *, uint16_t *, uint8_t *);
static unsigned checks, led_calls, tx_calls;
static int led;
static HAL_StatusTypeDef tx_status;
static CAN_TxHeaderTypeDef captured;
static uint8_t captured_data[8];
CAN_HandleTypeDef hcan;
void LED_ON(void) { led=1; led_calls++; }
void LED_OFF(void) { led=0; led_calls++; }
HAL_StatusTypeDef HAL_CAN_AddTxMessage(CAN_HandleTypeDef *h, const CAN_TxHeaderTypeDef *head,
                                     uint8_t *data, uint32_t *mailbox)
{
    (void)h; tx_calls++; captured=*head; memcpy(captured_data,data,8); *mailbox=1;
    return tx_status;
}
#define CHECK(c) do { checks++; if (!(c)) { fprintf(stderr,"FAIL line %d: %s\n",__LINE__,#c); return 1; } } while(0)
static int same_record(const last_can_cmd_t *a, const last_can_cmd_t *b)
{ return a->cmd==b->cmd && a->cmd_seq==b->cmd_seq && a->value==b->value && a->valid==b->valid; }
int main(void)
{
    uint8_t d[8], ack[8], op, result;
    uint16_t seq, value;
    Gatway_Cmd_t cmd;
    last_can_cmd_t last={0}, saved;
    unsigned calls;
    host_pack(0xF1,0,1,d);
    CHECK(d[0]==0xF1 && d[1]==0 && d[2]==0 && d[6]==1 && d[7]==0);
    CHECK(On_Cmd(d,&cmd,&last));
    CHECK(last.valid && last.cmd_seq==0 && last.value==1 && led==1 && led_calls==1 && g_can_cmd_execute_count==1);
    CHECK(On_Cmd(d,&cmd,&last));
    CHECK(led_calls==1 && g_can_cmd_execute_count==1);
    saved=last;
    host_pack(0xF1,0,0,d);
    CHECK(!On_Cmd(d,&cmd,&last));
    CHECK(led==1 && led_calls==1 && same_record(&last,&saved));
    host_pack(0xA0,0,1,d);
    CHECK(!On_Cmd(d,&cmd,&last) && same_record(&last,&saved));
    host_pack(0xF1,1,2,d);
    CHECK(!On_Cmd(d,&cmd,&last));
    CHECK(!On_Cmd(d,&cmd,&last));
    CHECK(same_record(&last,&saved) && led_calls==1);
    host_pack(0xF1,1,0xFFFF,d);
    CHECK(!On_Cmd(d,&cmd,&last) && same_record(&last,&saved));
    host_pack(0xA0,1,0,d);
    CHECK(!On_Cmd(d,&cmd,&last) && same_record(&last,&saved));
    for (unsigned i=3;i<=5;i++) {
        host_pack(0xF1,1,0,d); d[i]=1;
        CHECK(!On_Cmd(d,&cmd,&last) && same_record(&last,&saved) && led_calls==1);
    }
    host_pack(0xF1,1,0,d);
    CHECK(On_Cmd(d,&cmd,&last));
    CHECK(led==0 && led_calls==2 && g_can_cmd_execute_count==2 && last.cmd_seq==1);
    CHECK(On_Cmd(d,&cmd,&last) && led_calls==2);
    host_pack(0xF1,0x1234,1,d);
    CHECK(d[1]==0x34 && d[2]==0x12);
    CHECK(On_Cmd(d,&cmd,&last) && cmd.cmd_seq==0x1234 && cmd.value==1);
    memset(ack,0xCC,8);
    Ack_Pack(ack,cmd.cmd,cmd.cmd_seq,cmd.value,0x01);
    CHECK(ack[0]==0xF1 && ack[1]==0x34 && ack[2]==0x12 && ack[3]==0 && ack[4]==0 && ack[5]==1 && ack[6]==0 && ack[7]==1);
    CHECK(host_ack(ack,&op,&seq,&value,&result));
    CHECK(op==0xF1 && seq==0x1234 && value==1 && result==1);
    Ack_Pack(ack,0xF1,0xABCD,0x1234,0xFF);
    CHECK(host_ack(ack,&op,&seq,&value,&result) && seq==0xABCD && value==0x1234 && result==0xFF);
    CHECK(!host_ack(NULL,&op,&seq,&value,&result));
    calls=led_calls;
    host_pack(0xF1,0xFFFF,0,d);
    CHECK(On_Cmd(d,&cmd,&last));
    host_pack(0xF1,0,1,d);
    CHECK(On_Cmd(d,&cmd,&last) && last.cmd_seq==0 && led_calls==calls+2);
    /* Adjacent wrap only: this does NOT prove safety against delayed frames after a full cycle. */
    tx_status=HAL_OK; calls=tx_calls;
    Bsp_Can_Send(ack,ACK_CAN_ID,8);
    CHECK(tx_calls==calls+1 && g_can_tx_fail_count==0);
    CHECK(captured.StdId==ACK_CAN_ID && captured.DLC==8 && captured.IDE==CAN_ID_STD && captured.RTR==CAN_RTR_DATA && memcmp(captured_data,ack,8)==0);
    tx_status=HAL_BUSY; calls=tx_calls;
    Bsp_Can_Send(ack,ACK_CAN_ID,8);
    CHECK(tx_calls==calls+1 && g_can_tx_fail_count==1);
    tx_status=HAL_ERROR;
    Bsp_Can_Send(ack,ACK_CAN_ID,8);
    CHECK(g_can_tx_fail_count==2);
    tx_status=HAL_OK;
    Bsp_Can_Send(ack,ACK_CAN_ID,8);
    CHECK(g_can_tx_fail_count==2);
    /* Submission failure must not erase successful execution/deduplication. */
    calls=led_calls; host_pack(0xF1,0,1,d);
    CHECK(On_Cmd(d,&cmd,&last) && led_calls==calls);
    HeartBeat_Pack(d,HEARTBEAT_NOLMEL,0x12345678);
    CHECK(d[0]==1 && d[1]==1 && d[2]==0 && d[3]==0 && d[4]==0x78 && d[5]==0x56 && d[6]==0x34 && d[7]==0x12);
    for (unsigned i=1;i<=65536;i++) {
        HeartBeat_Pack(d,HEARTBEAT_NOLMEL,i);
        CHECK(((uint16_t)d[2] | ((uint16_t)d[3]<<8))==(uint16_t)i);
    }
    /* 0x01 node info: no-parameter query, value field must be zero. */
    calls=led_calls;
    unsigned execs=g_can_cmd_execute_count;
    host_pack(0x01,0x21,0,d);
    CHECK(d[0]==0x01 && d[1]==0x21 && d[2]==0 && d[3]==0 && d[4]==0 && d[5]==0 && d[6]==0 && d[7]==0);
    CHECK(On_Cmd(d,&cmd,&last));
    CHECK(cmd.cmd==0x01 && cmd.value==0 && last.valid && last.cmd==0x01 && last.cmd_seq==0x21 && last.value==0);
    CHECK(On_Cmd(d,&cmd,&last));                 /* identical repeat: ACK again, no re-execution */
    CHECK(led_calls==calls && g_can_cmd_execute_count==execs);
    saved=last;
    host_pack(0x01,0x22,0,d); d[6]=1;            /* no-parameter command carrying a non-zero value */
    CHECK(!On_Cmd(d,&cmd,&last) && same_record(&last,&saved));

    /* 0x10 set sample period: 1000..3000 ms, echo value, dedup keeps the first result. */
    CHECK(g_modbus_period==3000);
    host_pack(0x10,0x31,2000,d);
    CHECK(d[0]==0x10 && d[6]==0xD0 && d[7]==0x07);
    CHECK(On_Cmd(d,&cmd,&last) && g_modbus_period==2000);
    CHECK(last.cmd==0x10 && last.cmd_seq==0x31 && last.value==2000 && last.valid);
    CHECK(On_Cmd(d,&cmd,&last) && g_modbus_period==2000);   /* retry, same seq + same value: accepted, not re-applied */
    saved=last;
    host_pack(0x10,0x31,3000,d);                 /* retry, same seq but different value */
    CHECK(!On_Cmd(d,&cmd,&last) && g_modbus_period==2000 && same_record(&last,&saved));
    host_pack(0x10,0x32,999,d);
    CHECK(!On_Cmd(d,&cmd,&last) && g_modbus_period==2000 && same_record(&last,&saved));
    host_pack(0x10,0x33,3001,d);
    CHECK(!On_Cmd(d,&cmd,&last) && g_modbus_period==2000 && same_record(&last,&saved));
    host_pack(0x10,0x34,1000,d);
    CHECK(On_Cmd(d,&cmd,&last) && g_modbus_period==1000);
    host_pack(0x10,0x35,3000,d);
    CHECK(On_Cmd(d,&cmd,&last) && g_modbus_period==3000);
    printf("PASS: %u assertions; command, duplicate, conflict, invalid input, wire format, submission failure, heartbeat wrap, node info, sample period.\n",checks);
    return 0;
}
"""


def main():
    parser=argparse.ArgumentParser(description=__doc__)
    parser.add_argument('--node',type=Path,default=ROOT / "nodes" / "STM32F103ZET6_TempHumidity")
    parser.add_argument('--cc',default='gcc')
    args=parser.parse_args()
    compiler=shutil.which(args.cc)
    if not compiler or 'arm-none-eabi' in compiler.lower():
        parser.error('Native GCC required; pass --cc path/to/native/gcc.exe')
    paths=[args.node/'App/Src/Bsp_Can.c',args.node/'App/Inc/Bsp_Can.h',
           ROOT/'App/Src/can_proto.c',ROOT/'App/Inc/bsp_can.h',
           args.node/'App/Src/app.c']
    sources=[p.read_text(encoding='utf-8-sig') for p in paths]
    out=ROOT/'build/host-tests'; out.mkdir(parents=True,exist_ok=True)
    stub=out/'include'; stub.mkdir(exist_ok=True)
    (stub/'can.h').write_text(STUB_CAN,encoding='utf-8')
    (stub/'app.h').write_text('#include <stdint.h>\n#include <stdbool.h>\n',encoding='utf-8')
    (stub/'cmsis_os2.h').write_text('typedef void *osMessageQueueId_t;\n',encoding='utf-8')
    (stub/'FreeRTOS.h').write_text('#include <stdint.h>\n', encoding='utf-8')
    (stub/'semphr.h').write_text('typedef void *SemaphoreHandle_t;\n', encoding='utf-8')
    (stub/'stream_buffer.h').write_text('typedef void *StreamBufferHandle_t;\n', encoding='utf-8')
    # Extracted functions run on one host thread, with no interrupts to mask.
    (stub/'task.h').write_text(
        '#define taskENTER_CRITICAL() ((void)0)\n'
        '#define taskEXIT_CRITICAL() ((void)0)\n',
        encoding='utf-8',
    )
    node='#include "Bsp_Can.h"\n#include "task.h"\nvoid LED_ON(void);\nvoid LED_OFF(void);\n'
    for name in ['g_can_tx_fail_count','g_can_cmd_execute_count']:
        found=re.search(r'^volatile\s+uint32_t\s+'+name+r'\s*;',sources[0],re.M)
        if not found: raise ValueError(f'Missing actual counter declaration: {name}')
        node+=found.group()+'\n'
    # Must keep the real initializer: an uninitialized period would make the Modbus task poll every loop.
    period=re.search(r'^volatile\s+uint16_t\s+g_modbus_period\s*=\s*(\d+)U?\s*;','\n'.join(sources),re.M)
    if not period: raise ValueError('Missing g_modbus_period definition with initializer')
    node+=period.group()+'\n'
    for name in ['On_Cmd','Bsp_Can_Send','Ack_Pack','HeartBeat_Pack']:
        node+=extract_function(sources[0],name)
    gw='#include <stdbool.h>\n#define APP_APPLICATION_H\n#include "bsp_can.h"\n#include <stddef.h>\n'
    for name in ['Can_Cmd_Pack','On_Ack']:
        gw+=extract_function(sources[2],name)
    gw+=r"""
void host_pack(uint8_t op,uint16_t seq,uint16_t value,uint8_t *data)
{ can_cmd_t c={0}; c.cmd=(CAN_CMD_t)op; c.cmd_seq=seq; c.value=value; Can_Cmd_Pack(c,data); }
int host_ack(uint8_t *data,uint8_t *op,uint16_t *seq,uint16_t *value,uint8_t *result)
{ can_ack_t a={0}; if (!On_Ack(data,&a)) return 0; *op=(uint8_t)a.cmd; *seq=a.cmd_seq; *value=a.value; *result=a.result; return 1; }
"""
    files=[out/'node_actual.c',out/'gateway_actual.c',out/'test_main.c']
    for p,s in zip(files,[node,gw,HARNESS]): p.write_text(s,encoding='utf-8')
    common=[compiler,'-std=c11','-Wall','-Wextra','-Werror','-I',str(stub)]
    objects=[]
    for i,p in enumerate(files):
        obj=p.with_suffix('.o'); objects.append(obj)
        includes=args.node/'App/Inc' if i!=1 else ROOT/'App/Inc'
        subprocess.run(common+['-I',str(includes),'-c',str(p),'-o',str(obj)],check=True)
    exe=out/'test_can_protocol.exe'
    subprocess.run([compiler,*map(str,objects),'-o',str(exe)],check=True)
    completed=subprocess.run([str(exe)],text=True,capture_output=True,timeout=15)
    print(completed.stdout,end=''); print(completed.stderr,end='',file=sys.stderr)
    report={'exit_code':completed.returncode,'scope':'host functions only; no RTOS/CAN hardware simulation',
            'compiler':compiler,'sources':{str(p):hashlib.sha256(p.read_bytes()).hexdigest() for p in paths},
            'stdout':completed.stdout,'stderr':completed.stderr}
    (out/'report.json').write_text(json.dumps(report,indent=2,ensure_ascii=False),encoding='utf-8')
    return completed.returncode

if __name__=='__main__':
    sys.exit(main())
