#include "imu_history.h"
#include "bsp_flash.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>

#define BASE 0x00024000U
#define BYTES 0x4000U
#define SECTOR 4096U

static uint8_t flash[BYTES];
static bool fail_commit;
static uint32_t fail_read_addr;
static uint32_t ignore_erase_addr;
static unsigned erases;

static size_t Offset(uint32_t address, size_t length)
{
    assert(address >= BASE && address < BASE + BYTES);
    assert(length <= BYTES - (address - BASE));
    return address - BASE;
}

bool Bsp_Flash_Read(uint32_t address, uint8_t *data, uint16_t length)
{
    if (address == fail_read_addr)
    {
        return false;
    }
    memcpy(data, flash + Offset(address, length), length);
    return true;
}

bool Bsp_Flash_PageProgram(uint32_t address, const uint8_t *data, uint16_t length)
{
    size_t offset = Offset(address, length);
    assert(length > 0U && offset / 256U == (offset + length - 1U) / 256U);
    if (fail_commit && length == 2U)
    {
        return false;
    }
    for (uint16_t index = 0; index < length; index++)
    {
        assert((flash[offset + index] & data[index]) == data[index]);
        flash[offset + index] &= data[index];
    }
    return true;
}

bool Bsp_Flash_EraseSector(uint32_t address)
{
    size_t offset = Offset(address, SECTOR);
    assert(offset % SECTOR == 0U);
    if (address != ignore_erase_addr)
    {
        memset(flash + offset, 0xFF, SECTOR);
    }
    erases++;
    return true;
}

int main(void)
{
    const imu_history_record_t sample = {.received_at_ms = 5000U, .sample_seq = 65535U,
                                         .accel = {932, INT16_MIN, INT16_MAX}, .gyro = {-481, 64, 107}};
    imu_history_record_t latest[IMU_HISTORY_CAPACITY];
    uint32_t problem_addr = 0U;
    memset(flash, 0xFF, sizeof(flash));
    fail_read_addr = BASE + 256U;
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_READ_FAILED && problem_addr == fail_read_addr);
    assert(!Imu_History_Append(&sample) && erases == 0U);
    fail_read_addr = 0U;
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_OK && Imu_History_GetLatest(latest) == 0U);
    assert(Imu_History_Append(&sample));
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_OK && Imu_History_GetLatest(latest) == 1U);
    assert(latest[0].record_seq == 1U && latest[0].received_at_ms == sample.received_at_ms);
    assert(latest[0].sample_seq == sample.sample_seq);
    assert(memcmp(latest[0].accel, sample.accel, sizeof(sample.accel)) == 0);
    assert(memcmp(latest[0].gyro, sample.gyro, sizeof(sample.gyro)) == 0);

    fail_commit = true;
    assert(!Imu_History_Append(&sample));
    fail_commit = false;
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_OK && Imu_History_GetLatest(latest) == 1U);
    assert(Imu_History_Append(&sample));
    flash[2U * 32U + 14U] ^= 4U;
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_OK && Imu_History_GetLatest(latest) == 1U && latest[0].record_seq == 1U);
    for (unsigned index = 0; index < 520U; index++)
    {
        assert(Imu_History_Append(&sample));
    }
    assert(erases == 1U && Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_OK && Imu_History_GetLatest(latest) == IMU_HISTORY_CAPACITY);
    for (unsigned index = 0; index < IMU_HISTORY_CAPACITY; index++)
    {
        assert(latest[index].record_seq == 521U - index);
    }

    memset(flash, 0xFF, sizeof(flash));
    flash[SECTOR] = 0x12U;
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_UNRECOGNIZED && problem_addr == BASE + SECTOR);
    assert(!Imu_History_Append(&sample));
    assert(flash[SECTOR] == 0x12U && erases == 1U);

    ignore_erase_addr = BASE + SECTOR;
    assert(!Imu_History_Format(&problem_addr) && problem_addr == BASE + SECTOR);
    assert(!Imu_History_Append(&sample) && flash[SECTOR] == 0x12U);
    ignore_erase_addr = 0U;
    assert(Imu_History_Format(&problem_addr) && Imu_History_GetLatest(latest) == 0U);
    assert(erases == 9U && Imu_History_Append(&sample));
    assert(Imu_History_Init(&problem_addr) == IMU_HISTORY_INIT_OK && Imu_History_GetLatest(latest) == 1U);
    assert(latest[0].record_seq == 1U);
    puts("PASS: record recovery, sector protection, explicit IMU format, erase verification and restart");
    return 0;
}
