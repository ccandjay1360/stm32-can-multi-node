#include "can_proto.h"
#include "FreeRTOS.h"
#include "app_config.h"
#include "bsp_can.h"
#include "bsp_uart1.h"
#include <stdlib.h>
#include <string.h>

static struct
{
    uint32_t id;
    uint32_t rx_ms;
    uint8_t data[8];
} imu_pending;

static node_info_t g_node_info[2];

void On_Heartbeat(uint32_t std_id, uint8_t state)
{
    if (state != 0x00 && state != 0x01)
    {
        return;
    }

    if (std_id == TEMP_HUMI_HEARTBEAT_CAN_ID)
    {
        portENTER_CRITICAL();
        g_node_info[0].online = 1;
        g_node_info[0].sensor_fault = (state == 1);
        g_node_info[0].last_rx_ms = HAL_GetTick();
        if (g_node_info[0].sensor_fault == 1)
        {
            g_node_info[0].has_measurement = 0;
        }
        portEXIT_CRITICAL();
    }
    else if (std_id == MPU6050_HEARTBEAT_CAN_ID)
    {
        portENTER_CRITICAL();
        g_node_info[1].online = 1;
        g_node_info[1].sensor_fault = (state == 1);
        g_node_info[1].last_rx_ms = HAL_GetTick();
        if (g_node_info[1].sensor_fault == 1)
        {
            g_node_info[1].has_measurement = 0;
            imu_pending.id = 0U;
        }
        portEXIT_CRITICAL();
    }
}

bool On_Ack(uint8_t *data, can_ack_t *ack)
{
    if (data == NULL)
    {
        return false;
    }
    if (data[3] != 0 || data[4] != 0)
    {
        return false;
    }
    ack->cmd = data[0];
    ack->cmd_seq = ((uint16_t)data[1]) | ((uint16_t)data[2] << 8);
    ack->result = data[7];
    ack->value = ((uint16_t)data[5]) | ((uint16_t)data[6] << 8);
    return true;
}

bool On_Temp_Humi(uint8_t *data, temp_humi_t *t_h_data)
{
    if (data == NULL || t_h_data == NULL)
    {
        return false;
    }
    t_h_data->sample_seq = (uint16_t)data[0] | ((uint16_t)data[1] << 8);
    t_h_data->humi = ((uint16_t)data[2] | ((uint16_t)data[3] << 8));
    t_h_data->temp = ((int16_t)data[4] | ((int16_t)data[5] << 8));

    if (t_h_data->humi > 1000U)
    {
        return false;
    }
    return true;
}

static uint16_t Read_Le16(const uint8_t *data)
{
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static int16_t Read_Imu_Axis(const uint8_t *data)
{
    uint16_t raw = Read_Le16(data);
    return (int16_t)(raw <= INT16_MAX ? (int32_t)raw : (int32_t)raw - 65536);
}

bool On_Imu_Part(uint32_t std_id, const uint8_t *data, uint32_t now_ms)
{
    node_info_t *node = &g_node_info[1];

    uint16_t seq = Read_Le16(data);

    if (node->online == 0 || node->sensor_fault == 1 || (node->has_measurement == 1 && seq == node->last_sample_seq))
    {
        return false;
    }

    if (imu_pending.id == 0U || seq != Read_Le16(imu_pending.data) || now_ms - imu_pending.rx_ms >= 100U)
    {
        imu_pending.id = std_id;
        imu_pending.rx_ms = now_ms;
        memcpy(imu_pending.data, data, sizeof(imu_pending.data));
        return false;
    }

    if (std_id == imu_pending.id)
    {
        return false;
    }

    bool is_accel = (std_id == MPU6050_ACCEL_CAN_ID);
    const uint8_t *accel = is_accel ? data : imu_pending.data;
    const uint8_t *gyro = is_accel ? imu_pending.data : data;

    portENTER_CRITICAL();
    for (uint8_t offset = 0; offset < 3U; offset++)
    {
        node->sample.imu.accel[offset] = Read_Imu_Axis(accel + 2U + 2U * offset);
        node->sample.imu.gyro[offset] = Read_Imu_Axis(gyro + 2U + 2U * offset);
    }
    node->last_sample_seq = seq;
    node->last_measurement_rx_ms = now_ms;
    node->has_measurement = 1U;
    portEXIT_CRITICAL();

    imu_pending.id = 0U;
    return true;
}

void Can_Cmd_Pack(can_cmd_t cmd, uint8_t *data)
{
    data[0] = cmd.cmd;
    data[1] = cmd.cmd_seq;
    data[2] = (uint8_t)(cmd.cmd_seq >> 8);
    data[3] = 0;
    data[4] = 0;
    data[5] = 0;
    data[6] = 0;
    data[7] = 0;

    if (cmd.cmd == CAN_CMD_SET_LED || cmd.cmd == CAN_CMD_SET_SAMPLE_PERIOD)
    {
        data[6] = cmd.value;
        data[7] = (uint8_t)(cmd.value >> 8);
    }
}

void Node_CheckOnline(void)
{
    uint32_t now = HAL_GetTick();
    uint8_t t_h_online = 1;
    uint8_t imu_online = 1;
    /* 仅在在线状态发生变化时打印，避免周期调用刷屏 */
    static uint8_t s_last_t_h_online = 0xFFU;
    static uint8_t s_last_imu_online = 0xFFU;
    app_config_t config = {0};
    App_Config_Get(&config);
    portENTER_CRITICAL();
    if ((uint32_t)(now - g_node_info[0].last_rx_ms) >= config.heartbeat_timeout_ms)
    {
        g_node_info[0].online = 0;
        g_node_info[0].has_measurement = 0;
    }
    t_h_online = g_node_info[0].online;
    if ((uint32_t)(now - g_node_info[1].last_rx_ms) >= config.heartbeat_timeout_ms)
    {
        g_node_info[1].online = 0;
        g_node_info[1].has_measurement = 0;
        imu_pending.id = 0U;
    }
    imu_online = g_node_info[1].online;
    portEXIT_CRITICAL();

    if (t_h_online != s_last_t_h_online || imu_online != s_last_imu_online)
    {
        s_last_t_h_online = t_h_online;
        s_last_imu_online = imu_online;
        Printf("node online: t_h=%u imu=%u\r\n", t_h_online, imu_online);
    }
}

bool Can_Proto_Reqeust(can_cmd_t submit)
{
    if (osMessageQueuePut(g_can_proto_reqeust_q, &submit, 0, 0) != osOK)
    {
        return false;
    }
    return true;
}

measure_result_t Node_UpdateMeasurement(temp_humi_t measurement, uint32_t measurement_rx_ms)
{
    measure_result_t result = MEASUREMENT_NEW;

    portENTER_CRITICAL();
    if (g_node_info[0].has_measurement != 0U &&
        measurement.sample_seq == g_node_info[0].last_sample_seq)
    {
        if (measurement.temp == g_node_info[0].sample.env.temp &&
            measurement.humi == g_node_info[0].sample.env.humi)
        {
            result = MEASUREMENT_DUPLICATE;
        }
        else
        {
            result = MEASUREMENT_CONFLICT;
        }
    }
    else
    {
        g_node_info[0].has_measurement = 1U;
        g_node_info[0].last_sample_seq = measurement.sample_seq;
        g_node_info[0].sample.env.temp = measurement.temp;
        g_node_info[0].sample.env.humi = measurement.humi;
        g_node_info[0].last_measurement_rx_ms = measurement_rx_ms;
    }
    portEXIT_CRITICAL();

    return result;
}

void Node_GetSnapshot(node_info_t *snapshot)
{
    if (snapshot == NULL)
    {
        return;
    }
    portENTER_CRITICAL();
    snapshot[0] = g_node_info[0];
    snapshot[1] = g_node_info[1];
    portEXIT_CRITICAL();
}
