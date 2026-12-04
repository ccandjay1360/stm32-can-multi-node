#ifndef __BSP_MODBUS_H
#define __BSP_MODBUS_H
#include "FreeRTOS.h"
#include "semphr.h"
#include "stream_buffer.h"
#include "stdbool.h"

#define MODBUS_TX_MODE 1
#define MODBUS_RX_MODE 0

typedef enum {
    MODBUS_OK,
    MODBUS_TIMEOUT,
    MODBUS_BAD_SLAVE,
    MODBUS_BAD_FUNCTION,
    MODBUS_BAD_LENGTH,
    MODBUS_BAD_CRC,
    MODBUS_EXCEPTION,
    MODBUS_UART_ERROR
} ModbusStatus_t;

typedef struct
{
    int16_t temperature_dC; /* 温度，单位 0.1 °C，例如 -12 表示 -1.2 °C */
    uint16_t humidity_dRH;  /* 湿度，单位 0.1 %RH */
} Kth2rMeasurement_t;

extern SemaphoreHandle_t g_modbus_send_s;
extern StreamBufferHandle_t g_modbus_rx_buf;
typedef struct
{
    Kth2rMeasurement_t measurement;
    uint32_t sampled_at_ms;
    uint16_t sample_seq;
} sensor_sample_t;

uint16_t Modbus_Crc16(const uint8_t *data, uint16_t length);

ModbusStatus_t ModbusRtu_ReadHoldingRegisters(
    uint8_t slave,
    uint16_t start_address,
    uint16_t register_count);

ModbusStatus_t Kth2r_ReadMeasurement(Kth2rMeasurement_t *measurement);

void Set_Modbus_Mode(uint8_t pin_set);

void Bsp_Modbus_Init(void);

bool Modbus_Restore_Uart_Rx(void);

uint8_t Modbus_Get_Restore_Flag(void);

#endif
