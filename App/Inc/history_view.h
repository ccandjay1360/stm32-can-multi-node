#ifndef __HISTORY_VIEW_H
#define __HISTORY_VIEW_H

#include "history_store.h"
#include "imu_history.h"
#include <stdbool.h>

#define HISTORY_VIEW_CAPACITY 8U

typedef enum
{
    HISTORY_VIEW_REQUEST_NONE = 0,
    HISTORY_VIEW_REQUEST_READ,
    HISTORY_VIEW_REQUEST_FORMAT,
    HISTORY_VIEW_REQUEST_READ_IMU,
    HISTORY_VIEW_REQUEST_FORMAT_IMU
} history_view_request_t;

typedef struct
{
    uint16_t count;
    bool ready;
    bool can_format_imu;
    history_view_request_t request;
    union
    {
        history_record_t env[HISTORY_VIEW_CAPACITY];
        imu_history_record_t imu[IMU_HISTORY_CAPACITY];
    } records;
} history_view_t;

bool History_View_Request(void);
bool History_View_RequestImu(void);
bool History_View_Format(void);
bool History_View_FormatImu(void);
bool History_View_Poll(history_view_t *view);

#endif
