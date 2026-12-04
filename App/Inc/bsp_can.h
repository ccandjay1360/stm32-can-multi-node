#ifndef __BSP_CAN_H
#define __BSP_CAN_H
#include "app.h"
#include "can.h"
#include "cmsis_os2.h"

#define TEMP_HUMI_HEARTBEAT_CAN_ID 0x101
#define MPU6050_HEARTBEAT_CAN_ID   0x102
#define TEMP_HUMI_CAN_ID           0x201
#define MPU6050_ACCEL_CAN_ID       0x302
#define MPU6050_GYRO_CAN_ID        0x402

#define CMD_CAN_ID_TEMP            0x01
#define CMD_CAN_ID_IMU             0x02
#define ACK_CAN_ID_TEMP            0x11
#define ACK_CAN_ID_IMU             0x12
#define ACK_CAN_ID                 0x11

typedef enum {
    CAN_PROTO_SOURCE_KEY = 0,
    CAN_PROTO_SOURCE_POLL,
} can_source_t;

typedef enum {
    CAN_CMD_SET_LED           = 0xF1,
    CAN_CMD_GET_TEMP_HUMI     = 0xF2,
    CAN_CMD_GET_NODE_INFO     = 0x01,
    CAN_CMD_SET_SAMPLE_PERIOD = 0x10,
} CAN_CMD_t;

typedef enum {
    TXN_NONE = 0,      // 尚未处理事务
    TXN_PENDING,       // 正在处理
    TXN_SUCCESS,       // 节点确认成功
    TXN_REJECTED,      // 节点明确拒绝
    TXN_UNCONFIRMED,   // 提交过发送，但没有得到最终确认
    TXN_SUBMIT_FAILED, //
} txn_result_t;

typedef struct
{
    CAN_RxHeaderTypeDef header;
    uint8_t data[8];
} Msg_Rx_t;

typedef struct
{
    CAN_CMD_t cmd;
    uint16_t cmd_seq;
    uint16_t value;
    uint32_t now_ms;
    can_source_t source;
    uint8_t target;
} can_cmd_t;

typedef struct
{
    CAN_CMD_t cmd;
    uint16_t cmd_seq;
    uint16_t value;
    uint8_t result;
} can_ack_t;

typedef struct
{
    uint16_t sample_seq;
    uint16_t humi;
    int16_t temp;
} temp_humi_t;

typedef struct
{
    uint16_t a_sample_seq;
    uint16_t ax;
    uint16_t ay;
    uint16_t az;
} mpu6050_accel_t;

typedef struct
{
    uint16_t g_sample_seq;
    uint16_t gx;
    uint16_t gy;
    uint16_t gz;
} mpu6050_gyro_t;

typedef struct
{
    uint8_t online;
    uint8_t sensor_fault;
    uint32_t last_rx_ms;

    uint8_t has_measurement;
    uint16_t last_sample_seq;
    uint32_t last_measurement_rx_ms;

    union {
        struct {
            int16_t temp;
            uint16_t humi;
        } env;
        struct {
            int16_t accel[3];
            int16_t gyro[3];
        } imu;
    } sample;
} node_info_t;

typedef struct
{
    uint32_t last_tx_ms;
} Gatway_state_t;

typedef struct
{
    uint32_t tx_done_at;
    uint32_t is_tx_done;
} can_tx_t;

extern osMessageQueueId_t can_rx_q;

uint8_t Bsp_Can_Init(void);

CAN_TxHeaderTypeDef Build_Can_Std_Header(uint32_t StdID);

bool Bsp_Can_Send(CAN_HandleTypeDef *hcan, const CAN_TxHeaderTypeDef *pHeader,
                  uint8_t *data, uint32_t *pTxMailbox);

uint8_t Bsp_Can_Recieve_Std(CAN_HandleTypeDef *hcan, CAN_RxHeaderTypeDef *pHeader, uint8_t *data);

void Can_Get_Tx_Done(can_tx_t *can_tx);

#endif
