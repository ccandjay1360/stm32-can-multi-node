#include "history_store.h"
#include "bsp_flash.h"
#include "bsp_uart1.h"

#define HISTORY_BASE_ADDR 0x00020000U
#define HISTORY_SECTOR_SIZE 4096U
#define HISTORY_SECTOR_COUNT 4U
#define HISTORY_RECORD_SIZE 20U
#define HISTORY_RECORDS_PER_SECTOR (HISTORY_SECTOR_SIZE / HISTORY_RECORD_SIZE)
#define HISTORY_TOTAL_RECORDS (HISTORY_RECORDS_PER_SECTOR * HISTORY_SECTOR_COUNT)

static uint16_t next_index = HISTORY_TOTAL_RECORDS + 1U;
static uint32_t next_record_seq;

static uint32_t Index_cacul(uint16_t index)
{
    uint16_t sector_index = index / HISTORY_RECORDS_PER_SECTOR; // 计算在哪个扇区
    uint16_t slot_index = index % HISTORY_RECORDS_PER_SECTOR;   // 计算在扇区的哪个索引

    return HISTORY_BASE_ADDR + sector_index * HISTORY_SECTOR_SIZE + slot_index * HISTORY_RECORD_SIZE; // 返回最终地址
}

static uint16_t Crc16(const uint8_t *data, uint16_t length)
{
    uint16_t crc = 0xFFFFU;

    for (uint16_t i = 0; i < length; i++)
    {
        crc ^= data[i];

        for (uint8_t bit = 0; bit < 8; bit++)
        {
            if ((crc & 1U) != 0U)
                crc = (crc >> 1) ^ 0xA001U;
            else
                crc >>= 1;
        }
    }

    return crc;
}

bool History_Store_Init(void)
{
    next_index = HISTORY_TOTAL_RECORDS + 1U;

    uint16_t sector_next[HISTORY_SECTOR_COUNT];

    for (uint16_t s = 0; s < HISTORY_SECTOR_COUNT; s++)
    {
        sector_next[s] = s * HISTORY_RECORDS_PER_SECTOR;
    }

    bool any_nonblank = false; // 整个记录区是否出现过非空内容
    bool found_valid = false;  // 是否找到过有效记录
    uint16_t valid_count = 0;
    uint16_t bad_header_count = 0;
    uint16_t bad_crc_count = 0;
    uint16_t bad_humi_count = 0;
    uint32_t first_nonblank_addr = 0;
    uint8_t first_nonblank[HISTORY_RECORD_SIZE] = {0};

    uint32_t max_record_seq = 0;
    uint16_t newest_sector = 0; // 最大序号所在的扇区

    for (uint16_t i = 0; i < HISTORY_TOTAL_RECORDS; i++)
    {
        uint32_t addr = Index_cacul(i);
        uint8_t temp_read[20] = {0};
        if (!Bsp_Flash_Read(addr, temp_read, 20))
        {
            Printf("history scan read failed slot=%u addr=0x%08lX\r\n",
                   (unsigned)i, (unsigned long)addr);
            return false;
        }
        bool is_blank = true;
        for (uint16_t j = 0; j < 20; j++)
        {
            if (temp_read[j] != 0xFF)
            {
                is_blank = false;
                break;
            }
        }
        if (is_blank)
        {
            continue;
        }
        if (!any_nonblank)
        {
            first_nonblank_addr = addr;
            for (uint16_t j = 0; j < HISTORY_RECORD_SIZE; j++)
            {
                first_nonblank[j] = temp_read[j];
            }
            any_nonblank = true;
        }

        uint16_t sector = i / HISTORY_RECORDS_PER_SECTOR;
        sector_next[sector] = i + 1U;
        if (temp_read[0] != 0x48 || temp_read[1] != 0x31 || temp_read[2] != 0x01 || temp_read[3] != 0x01)
        {
            bad_header_count++;
            continue;
        }
        uint16_t stored_crc = ((uint16_t)temp_read[18] << 8) |
                              (uint16_t)temp_read[19];

        if (stored_crc != Crc16(temp_read, 18))
        {
            bad_crc_count++;
            continue;
        }

        uint16_t humi =
            (uint16_t)temp_read[14] |
            ((uint16_t)temp_read[15] << 8);

        if (humi > 1000U)
        {
            bad_humi_count++;
            continue;
        }
        valid_count++;

        uint32_t record_seq = (uint32_t)temp_read[4] |
                              ((uint32_t)temp_read[5] << 8) |
                              ((uint32_t)temp_read[6] << 16) |
                              ((uint32_t)temp_read[7] << 24);
        if (!found_valid || record_seq > max_record_seq)
        {
            max_record_seq = record_seq;
            newest_sector = sector;
            found_valid = true;
        }
    }
    Printf("history scan valid=%u bad_header=%u bad_crc=%u bad_humi=%u\r\n",
           (unsigned)valid_count, (unsigned)bad_header_count,
           (unsigned)bad_crc_count, (unsigned)bad_humi_count);
    if (found_valid) // 如果找到过有效记录
    {
        next_index = sector_next[newest_sector];
        next_record_seq = max_record_seq + 1U;
        Printf("history ready next_slot=%u next_seq=%lu\r\n",
               (unsigned)next_index, (unsigned long)next_record_seq);
        return true;
    }

    if (!any_nonblank) // 当整个记录区都是0xFF时，从0开始写起
    {
        next_index = 0;
        next_record_seq = 0;
        Printf("history ready: empty\r\n");
        return true;
    }

    // 有非空内容，但没有任何有效记录，无法可靠恢复
    Printf("history no valid records; first addr=0x%08lX crc=%04X expected=%04X\r\n",
           (unsigned long)first_nonblank_addr,
           (unsigned)(((uint16_t)first_nonblank[18] << 8) | first_nonblank[19]),
           (unsigned)Crc16(first_nonblank, 18));
    for (uint16_t j = 0; j < HISTORY_RECORD_SIZE; j += 10U)
    {
        Printf("history bytes[%u..%u]: %02X %02X %02X %02X %02X %02X %02X %02X %02X %02X\r\n",
               (unsigned)j, (unsigned)(j + 9U),
               (unsigned)first_nonblank[j], (unsigned)first_nonblank[j + 1U],
               (unsigned)first_nonblank[j + 2U], (unsigned)first_nonblank[j + 3U],
               (unsigned)first_nonblank[j + 4U], (unsigned)first_nonblank[j + 5U],
               (unsigned)first_nonblank[j + 6U], (unsigned)first_nonblank[j + 7U],
               (unsigned)first_nonblank[j + 8U], (unsigned)first_nonblank[j + 9U]);
    }
    return false;
}

bool History_Store_Format(void)
{
    uint8_t verify[128];
    next_index = HISTORY_TOTAL_RECORDS + 1U;

    Printf("history format start addr=0x%08lX size=%lu\r\n",
           (unsigned long)HISTORY_BASE_ADDR,
           (unsigned long)(HISTORY_SECTOR_COUNT * HISTORY_SECTOR_SIZE));
    for (uint16_t sector = 0; sector < HISTORY_SECTOR_COUNT; sector++)
    {
        uint32_t addr = HISTORY_BASE_ADDR + sector * HISTORY_SECTOR_SIZE;
        if (!Bsp_Flash_EraseSector(addr))
        {
            Printf("history format erase failed addr=0x%08lX\r\n", (unsigned long)addr);
            return false;
        }
        for (uint16_t offset = 0; offset < HISTORY_SECTOR_SIZE; offset += sizeof(verify))
        {
            if (!Bsp_Flash_Read(addr + offset, verify, sizeof(verify)))
            {
                Printf("history format read failed addr=0x%08lX\r\n",
                       (unsigned long)(addr + offset));
                return false;
            }
            for (uint16_t i = 0; i < sizeof(verify); i++)
            {
                if (verify[i] != 0xFFU)
                {
                    Printf("history format verify failed addr=0x%08lX value=%02X\r\n",
                           (unsigned long)(addr + offset + i), (unsigned)verify[i]);
                    return false;
                }
            }
        }
    }

    next_index = 0;
    next_record_seq = 0;
    Printf("history format done; ready: empty\r\n");
    return true;
}

bool History_Store_Write(uint16_t index, uint32_t record_seq, const history_sample_t *sample)
{
    if (sample == NULL || index >= HISTORY_TOTAL_RECORDS || sample->humi > 1000U)
    {
        return false;
    }

    uint8_t record[20] = {0};

    record[0] = 0x48;
    record[1] = 0x31;

    record[2] = 0x01;
    record[3] = 0x01;

    record[4] = (uint8_t)record_seq;
    record[5] = (uint8_t)(record_seq >> 8);
    record[6] = (uint8_t)(record_seq >> 16);
    record[7] = (uint8_t)(record_seq >> 24);

    record[8] = (uint8_t)sample->received_at_ms;
    record[9] = (uint8_t)(sample->received_at_ms >> 8);
    record[10] = (uint8_t)(sample->received_at_ms >> 16);
    record[11] = (uint8_t)(sample->received_at_ms >> 24);

    record[12] = (uint8_t)sample->sample_seq;
    record[13] = (uint8_t)(sample->sample_seq >> 8);

    record[14] = (uint8_t)sample->humi;
    record[15] = (uint8_t)(sample->humi >> 8);

    uint16_t temp_raw = (uint16_t)sample->temp;

    record[16] = (uint8_t)temp_raw;
    record[17] = (uint8_t)(temp_raw >> 8);

    uint16_t crc = Crc16(record, 18);

    record[18] = crc >> 8;
    record[19] = crc;

    uint32_t addr = Index_cacul(index);

    uint8_t temp_read[20] = {0};
    if (!Bsp_Flash_Read(addr, temp_read, 20))
    {
        return false;
    }
    for (uint8_t i = 0; i < 20; i++)
    {
        if (temp_read[i] != 0xFF)
        {
            return false;
        }
    }
    if (!Bsp_Flash_Write(addr, record, 20))
    {
        return false;
    }
    if (!Bsp_Flash_Read(addr, temp_read, 20))
    {
        return false;
    }
    for (uint8_t i = 0; i < 20; i++)
    {
        if (record[i] != temp_read[i])
        {
            return false;
        }
    }
    return true;
}

bool History_Store_Append(const history_sample_t *sample)
{
    if (sample == NULL || sample->humi > 1000U || next_index > HISTORY_TOTAL_RECORDS)
    {
        return false;
    }
    uint16_t index = next_index;
    if (index == HISTORY_TOTAL_RECORDS)
    {
        index = 0;
    }
    if (index % HISTORY_RECORDS_PER_SECTOR == 0U)
    {
        uint32_t addr = Index_cacul(index);
        if (!Bsp_Flash_EraseSector(addr))
        {
            return false;
        }
    }
    uint32_t record_seq = next_record_seq++;

    next_index = index + 1;

    return History_Store_Write(index, record_seq, sample);
}

bool History_Store_Read(uint16_t index, uint32_t *record_seq, history_sample_t *out)
{
    if (out == NULL || record_seq == NULL || index >= HISTORY_TOTAL_RECORDS)
    {
        return false;
    }
    uint32_t addr = Index_cacul(index);
    uint8_t buf[20] = {0};
    if (!Bsp_Flash_Read(addr, buf, 20))
    {
        return false;
    }
    if (buf[0] != 0x48 || buf[1] != 0x31 || buf[2] != 0x01 || buf[3] != 0x01)
    {
        return false;
    }

    uint16_t stored_crc = ((uint16_t)buf[18] << 8) |
                          (uint16_t)buf[19];

    if (stored_crc != Crc16(buf, 18))
    {
        return false;
    }

    uint32_t candidate_seq = (uint32_t)buf[4] |
                             ((uint32_t)buf[5] << 8) |
                             ((uint32_t)buf[6] << 16) |
                             ((uint32_t)buf[7] << 24);

    history_sample_t candidate_sample = {
        .sample_seq = (uint16_t)buf[12] |
                      ((uint16_t)buf[13] << 8),

        .received_at_ms = (uint32_t)buf[8] |
                          ((uint32_t)buf[9] << 8) |
                          ((uint32_t)buf[10] << 16) |
                          ((uint32_t)buf[11] << 24),
        .humi = (uint16_t)buf[14] |
                ((uint16_t)buf[15] << 8),
        .temp = (uint16_t)buf[16] |
                ((uint16_t)buf[17] << 8),
    };

    if (candidate_sample.humi > 1000U)
    {
        return false;
    }

    *record_seq = candidate_seq;
    *out = candidate_sample;

    return true;
}

uint16_t History_Store_GetLatest(history_record_t *out, uint16_t capacity)
{
    if (out == NULL || capacity == 0 || next_index > HISTORY_TOTAL_RECORDS)
    {
        return 0;
    }

    uint16_t count = 0;
    uint16_t cursor = next_index;

    for (uint16_t i = 0; i < HISTORY_TOTAL_RECORDS; i++)
    {
        if (count == capacity)
        {
            break;
        }
        if (cursor == 0)
        {
            cursor = HISTORY_TOTAL_RECORDS - 1;
        }
        else
        {
            cursor--;
        }
        uint32_t record_req;
        history_sample_t sample;

        if (History_Store_Read(cursor, &record_req, &sample))
        {
            out[count].record_seq = record_req;
            out[count].sample = sample;
            count++;
        }
    }
    return count;
}
