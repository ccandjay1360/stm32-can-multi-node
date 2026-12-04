#include "imu_history.h"
#include "bsp_flash.h"
#include <string.h>

#define IMU_BASE_ADDR 0x00024000U
#define IMU_SECTOR_BYTES 4096U
#define IMU_SECTORS 4U
#define IMU_RECORD_BYTES 32U
#define IMU_PAGE_BYTES 256U
#define IMU_SLOTS_PER_SECTOR (IMU_SECTOR_BYTES / IMU_RECORD_BYTES)
#define IMU_CRC_OFFSET 28U
#define IMU_COMMIT_OFFSET 30U
#define IMU_COMMITTED 0x0000U

static const uint8_t magic[] = {'I', 'M', 1U, 0U};
static uint16_t used_slots[IMU_SECTORS];
static bool owned[IMU_SECTORS];
static bool ready;
static uint16_t write_sector;
static uint32_t newest_seq;
static uint16_t cached_count;
static struct
{
    imu_history_record_t record;
    uint16_t sector;
} cache[IMU_HISTORY_CAPACITY];

static uint32_t Read_Le(const uint8_t *bytes, unsigned length)
{
    uint32_t value = 0U;
    for (unsigned index = 0; index < length; index++)
    {
        value |= (uint32_t)bytes[index] << (8U * index);
    }
    return value;
}

static void Write_Le(uint8_t *bytes, uint32_t value, unsigned length)
{
    for (unsigned index = 0; index < length; index++)
    {
        bytes[index] = (uint8_t)(value >> (8U * index));
    }
}

static int16_t Read_Axis(const uint8_t *bytes)
{
    int32_t raw = (int32_t)Read_Le(bytes, 2U);
    return (int16_t)(raw <= INT16_MAX ? raw : raw - 65536);
}

static uint16_t Record_Crc(const uint8_t *bytes)
{
    uint16_t crc = 0xFFFFU;
    for (unsigned index = 0; index < IMU_CRC_OFFSET; index++)
    {
        crc ^= bytes[index];
        for (unsigned bit = 0; bit < 8U; bit++)
        {
            crc = (uint16_t)((crc >> 1) ^ ((crc & 1U) ? 0xA001U : 0U));
        }
    }
    return crc;
}

static bool Is_Blank(const uint8_t *bytes)
{
    for (unsigned index = 0; index < IMU_RECORD_BYTES; index++)
    {
        if (bytes[index] != 0xFFU)
        {
            return false;
        }
    }
    return true;
}

static void Cache_Record(const imu_history_record_t *sample, uint16_t sector)
{
    uint16_t position = 0;
    while (position < cached_count && cache[position].record.record_seq > sample->record_seq)
    {
        position++;
    }
    if (position == IMU_HISTORY_CAPACITY ||
        (position < cached_count && cache[position].record.record_seq == sample->record_seq))
    {
        return;
    }
    if (cached_count < IMU_HISTORY_CAPACITY)
    {
        cached_count++;
    }
    if (position + 1U < cached_count)
    {
        memmove(&cache[position + 1U], &cache[position],
                (cached_count - position - 1U) * sizeof(cache[0]));
    }
    cache[position].record = *sample;
    cache[position].sector = sector;
}

static imu_history_init_t Scan_Imu_History(uint32_t *problem_addr, bool expect_blank)
{
    static uint8_t page[IMU_PAGE_BYTES];
    ready = false;
    newest_seq = 0U;
    cached_count = 0U;
    write_sector = 0U;
    memset(used_slots, 0, sizeof(used_slots));
    memset(owned, 0, sizeof(owned));
    for (uint16_t sector = 0; sector < IMU_SECTORS; sector++)
    {
        uint32_t sector_addr = IMU_BASE_ADDR + sector * IMU_SECTOR_BYTES;
        for (uint16_t offset = 0; offset < IMU_SECTOR_BYTES; offset += IMU_PAGE_BYTES)
        {
            if (!Bsp_Flash_Read(sector_addr + offset, page, sizeof(page)))
            {
                *problem_addr = sector_addr + offset;
                return IMU_HISTORY_INIT_READ_FAILED;
            }
            for (uint16_t index = 0; index < IMU_PAGE_BYTES; index += IMU_RECORD_BYTES)
            {
                const uint8_t *bytes = page + index;
                if (Is_Blank(bytes))
                {
                    continue;
                }
                if (expect_blank)
                {
                    *problem_addr = sector_addr + offset + index;
                    return IMU_HISTORY_INIT_UNRECOGNIZED;
                }
                used_slots[sector] = (offset + index) / IMU_RECORD_BYTES + 1U;
                uint32_t record_seq = Read_Le(bytes + 4, 4U);
                if (memcmp(bytes, magic, sizeof(magic)) != 0 || record_seq == 0U ||
                    Read_Le(bytes + IMU_COMMIT_OFFSET, 2U) != IMU_COMMITTED ||
                    Read_Le(bytes + IMU_CRC_OFFSET, 2U) != Record_Crc(bytes))
                {
                    continue;
                }
                owned[sector] = true;
                imu_history_record_t record;
                record.record_seq = record_seq;
                record.received_at_ms = Read_Le(bytes + 8, 4U);
                record.sample_seq = (uint16_t)Read_Le(bytes + 12, 2U);
                for (unsigned axis = 0; axis < 3U; axis++)
                {
                    record.accel[axis] = Read_Axis(bytes + 14 + axis * 2U);
                    record.gyro[axis] = Read_Axis(bytes + 20 + axis * 2U);
                }
                Cache_Record(&record, sector);
                if (record_seq > newest_seq)
                {
                    newest_seq = record_seq;
                    write_sector = sector;
                }
            }
        }
        if (used_slots[sector] != 0U && !owned[sector])
        {
            *problem_addr = sector_addr;
            return IMU_HISTORY_INIT_UNRECOGNIZED;
        }
    }
    ready = true;
    return IMU_HISTORY_INIT_OK;
}

imu_history_init_t Imu_History_Init(uint32_t *problem_addr)
{
    return Scan_Imu_History(problem_addr, false);
}

bool Imu_History_Format(uint32_t *problem_addr)
{
    ready = false;
    for (uint16_t sector = 0; sector < IMU_SECTORS; sector++)
    {
        uint32_t address = IMU_BASE_ADDR + sector * IMU_SECTOR_BYTES;
        if (!Bsp_Flash_EraseSector(address))
        {
            *problem_addr = address;
            return false;
        }
    }
    return Scan_Imu_History(problem_addr, true) == IMU_HISTORY_INIT_OK;
}

bool Imu_History_Append(const imu_history_record_t *sample)
{
    if (!ready || sample == NULL || newest_seq == UINT32_MAX)
    {
        return false;
    }
    if (used_slots[write_sector] == IMU_SLOTS_PER_SECTOR)
    {
        uint16_t next_sector = (write_sector + 1U) % IMU_SECTORS;
        if (used_slots[next_sector] != 0U)
        {
            if (!owned[next_sector] ||
                !Bsp_Flash_EraseSector(IMU_BASE_ADDR + next_sector * IMU_SECTOR_BYTES))
            {
                ready = false;
                return false;
            }
            uint16_t retained = 0;
            for (uint16_t index = 0; index < cached_count; index++)
            {
                if (cache[index].sector != next_sector)
                {
                    cache[retained++] = cache[index];
                }
            }
            cached_count = retained;
            used_slots[next_sector] = 0U;
        }
        write_sector = next_sector;
    }

    uint32_t addr = IMU_BASE_ADDR + write_sector * IMU_SECTOR_BYTES +
                    used_slots[write_sector] * IMU_RECORD_BYTES;
    uint8_t bytes[IMU_RECORD_BYTES] = {0};
    uint8_t verify[IMU_RECORD_BYTES];
    memcpy(bytes, magic, sizeof(magic));
    Write_Le(bytes + 4, newest_seq + 1U, 4U);
    Write_Le(bytes + 8, sample->received_at_ms, 4U);
    Write_Le(bytes + 12, sample->sample_seq, 2U);
    for (unsigned axis = 0; axis < 3U; axis++)
    {
        Write_Le(bytes + 14 + axis * 2U, (uint16_t)sample->accel[axis], 2U);
        Write_Le(bytes + 20 + axis * 2U, (uint16_t)sample->gyro[axis], 2U);
    }
    Write_Le(bytes + IMU_CRC_OFFSET, Record_Crc(bytes), 2U);
    if (!Bsp_Flash_Read(addr, verify, sizeof(verify)) || !Is_Blank(verify) ||
        !Bsp_Flash_PageProgram(addr, bytes, IMU_COMMIT_OFFSET) ||
        !Bsp_Flash_Read(addr, verify, IMU_COMMIT_OFFSET) ||
        memcmp(bytes, verify, IMU_COMMIT_OFFSET) != 0 ||
        !Bsp_Flash_PageProgram(addr + IMU_COMMIT_OFFSET, bytes + IMU_COMMIT_OFFSET, 2U) ||
        !Bsp_Flash_Read(addr, verify, sizeof(verify)) || memcmp(bytes, verify, sizeof(bytes)) != 0)
    {
        ready = false;
        return false;
    }

    used_slots[write_sector]++;
    owned[write_sector] = true;
    imu_history_record_t record = *sample;
    record.record_seq = ++newest_seq;
    Cache_Record(&record, write_sector);
    return true;
}

uint16_t Imu_History_GetLatest(imu_history_record_t out[IMU_HISTORY_CAPACITY])
{
    if (!ready || out == NULL)
    {
        return 0U;
    }
    for (uint16_t index = 0; index < cached_count; index++)
    {
        out[index] = cache[index].record;
    }
    return cached_count;
}
