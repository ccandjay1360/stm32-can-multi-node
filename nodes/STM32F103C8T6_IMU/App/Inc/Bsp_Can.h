#ifndef BSP_CAN_H
#define BSP_CAN_H

#include <stdint.h>
#include <stdbool.h>
#include "FreeRTOS.h"
#include "queue.h"
#include "can.h"

#define HEARTBEAT_CAN_ID     0x102U
#define MPU6050_ACCEL_CAN_ID 0x302
#define MPU6050_GYRO_CAN_ID  0x402

/* 命令通道：本节点只监听 0x02，只用 0x12 回 ACK，与温湿度节点(0x01/0x11)互不干扰 */
#define CMD_CAN_ID           0x02U
#define ACK_CAN_ID           0x12U

#define CAN_CMD_GET_NODE_INFO     0x01U
#define CAN_CMD_SET_SAMPLE_PERIOD 0x10U

/* 采集周期合法区间，与网关档位表(500/100/200)对应 */
#define IMU_PERIOD_MIN_MS    100U
#define IMU_PERIOD_MAX_MS    500U

extern QueueHandle_t g_can_cmd_queue;

typedef struct
{
    CAN_RxHeaderTypeDef header;
    uint8_t data[8];
} Can_Rx_t;

typedef struct
{
    uint8_t cmd;
    uint16_t cmd_seq;
    uint16_t value;
} imu_cmd_t;

typedef struct
{
    uint8_t cmd;
    uint16_t cmd_seq;
    uint16_t value;
    bool valid;
} last_cmd_t;

void Bsp_Can_Init(void);
void Bsp_Can_Send(uint8_t *data, uint32_t stdid, uint8_t dlc);
void Ack_Pack(uint8_t *data, uint8_t cmd, uint16_t seq, uint16_t value, uint8_t result);
bool On_Cmd(uint8_t *data, imu_cmd_t *cmd, last_cmd_t *last_cmd);

#endif
