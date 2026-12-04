#ifndef __HISTORY_STORE_H
#define __HISTORY_STORE_H
#include "app.h"

typedef struct
{
    uint32_t received_at_ms;
    uint16_t sample_seq;
    uint16_t humi;
    int16_t temp;
} history_sample_t;

typedef struct
{
    uint32_t record_seq;
    history_sample_t sample;
} history_record_t;

bool History_Store_Write(uint16_t index, uint32_t record_seq, const history_sample_t *out);

bool History_Store_Read(uint16_t index, uint32_t *record_seq, history_sample_t *out);

bool History_Store_Init(void);

/* Explicitly erase and verify only the four history sectors. Call from the
 * storage task after the user confirms that their contents may be cleared. */
bool History_Store_Format(void);

bool History_Store_Append(const history_sample_t *sample);

uint16_t History_Store_GetLatest(history_record_t *out, uint16_t capacity);

#endif
