#ifndef __CAN_PROTO_H
#define __CAN_PROTO_H
#include "app.h"
#include "bsp_can.h"

typedef enum {
    MEASUREMENT_NEW = 0,   // 新样本：更新温湿度和“最后新样本时间”
    MEASUREMENT_DUPLICATE, // 同序号同数值：不更新“最后新样本时间”
    MEASUREMENT_CONFLICT,  // 同序号不同数值：拒绝，保留原有效值
} measure_result_t;

void On_Heartbeat(uint32_t std_id, uint8_t state);

bool On_Ack(uint8_t *data, can_ack_t *ack);

void Can_Cmd_Pack(can_cmd_t cmd, uint8_t *data);

void Node_CheckOnline(void);

bool Can_Proto_Reqeust(can_cmd_t submit);

bool On_Temp_Humi(uint8_t *data, temp_humi_t *t_h_data);

measure_result_t Node_UpdateMeasurement(temp_humi_t measurement, uint32_t last_measurement_rx_ms);

void Node_GetSnapshot(node_info_t *snapshot);

bool On_Imu_Part(uint32_t std_id, const uint8_t *data, uint32_t now_ms);

#endif
