#ifndef IMU_HISTORY_H
#define IMU_HISTORY_H

#include <stdbool.h>
#include <stdint.h>

#define IMU_HISTORY_CAPACITY 4U
#define IMU_HISTORY_INTERVAL_MS 5000U

typedef struct
{
    uint32_t record_seq;
    uint32_t received_at_ms;
    uint16_t sample_seq;
    int16_t accel[3];
    int16_t gyro[3];
} imu_history_record_t;

typedef enum
{
    IMU_HISTORY_INIT_OK,
    IMU_HISTORY_INIT_READ_FAILED,
    IMU_HISTORY_INIT_UNRECOGNIZED
} imu_history_init_t;

imu_history_init_t Imu_History_Init(uint32_t *problem_addr);
bool Imu_History_Format(uint32_t *problem_addr);
bool Imu_History_Append(const imu_history_record_t *sample);
uint16_t Imu_History_GetLatest(imu_history_record_t out[IMU_HISTORY_CAPACITY]);

#endif
