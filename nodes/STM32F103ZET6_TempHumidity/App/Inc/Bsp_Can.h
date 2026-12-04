#ifndef __BSP_CAN_H
#define __BSP_CAN_H
#include "can.h"
#include <stdbool.h>
#include "Bsp_Modbus.h"

#define HEARTBEAT_CAN_ID          0x101
#define ACK_CAN_ID                0x11
#define TEMP_HUMI_CAN_ID          0x201

#define CAN_CMD_SET_LED           0xF1
#define CAN_CMD_GET_NODE_INFO     0x01
#define CAN_CMD_SET_SAMPLE_PERIOD 0x10

typedef enum {
    HEARTBEAT_INIT = 0,
    HEARTBEAT_NOLMEL,
    HEARTBEAT_ERROR,
} heartbeat_state_t;

typedef enum {
    HEARTBEAT_ERROR_1 = 0,
} heartbeat_error_t;

#define CAN_RX_BUF_SIZE 32

typedef struct
{
    CAN_RxHeaderTypeDef header;
    uint8_t data[8];
} Can_Rx_t;

typedef struct
{
    Can_Rx_t can_rx[CAN_RX_BUF_SIZE];
    uint16_t push_index;
    uint16_t pop_index;
} CanRxRing_t;

typedef struct
{
    uint8_t cmd;
    uint16_t cmd_seq;
    uint16_t value;
} Gatway_Cmd_t;

typedef struct
{
    uint8_t cmd;
    uint16_t cmd_seq;
    uint16_t value;
    bool valid;
} last_can_cmd_t;

void Bsp_Can_Init(void);

void HeartBeat_Pack(uint8_t data[8], heartbeat_state_t state, uint32_t uptime_s);

void Bsp_Can_Send(uint8_t *data, uint32_t stdid, uint8_t dlc);

bool On_Cmd(uint8_t *data, Gatway_Cmd_t *cmd, last_can_cmd_t *last_cmd);

void Ack_Pack(uint8_t *data, uint8_t cmd, uint16_t cmd_seq, uint16_t value, uint8_t result);

void Temp_Humi_Pack(uint8_t data[8], uint16_t cmd_seq, uint16_t sample_seq, Kth2rMeasurement_t measurement);

#endif
