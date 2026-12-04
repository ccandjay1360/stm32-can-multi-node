#include "app.h"
#include "FreeRTOS.h"
#include "LED.h"
#include "app_config.h"
#include "bsp_can.h"
#include "bsp_flash.h"
#include "bsp_key.h"
#include "bsp_lcd.h"
#include "bsp_uart1.h"
#include "can.h"
#include "can_proto.h"
#include "cmsis_os2.h"
#include "config_store.h"
#include "gpio.h"
#include "history_store.h"
#include "history_view.h"
#include "iwdg.h"
#include "lv_port_disp.h"
#include "lv_port_indev.h"
#include "lv_port_tick.h"
#include "lvgl.h"
#include "main.h"
#include "task.h"
#include "ui_home.h"
#include "usart.h"
#include <string.h>

#define ERR_LOG_INIT 0xF1
#define ERR_CAN_INIT 0xF2
#define ERR_WATCHDOG_INIT 0xF3

#define WATCHDOG_CAN_BIT (1U << 0)
#define WATCHDOG_UI_BIT (1U << 1)
#define WATCHDOG_HISTORY_BIT (1U << 2)
#define WATCHDOG_KEY_BIT (1U << 3)

#define WATCHDOG_ALL_BITS (WATCHDOG_CAN_BIT | WATCHDOG_UI_BIT | WATCHDOG_HISTORY_BIT | WATCHDOG_KEY_BIT)

typedef enum
{
    CAN_PROTO_IDLE = 0,
    CAN_PROTO_SEND,
    CAN_PROTO_WAIT_TX,
    CAN_PROTO_WAIT_ACK,
    CAN_PROTO_ACK_TIMEOUT,
} can_proto_t;

typedef struct
{
    txn_result_t result; // 最近事务的处理结果
    uint16_t seq;        // 当前事务序号
    uint16_t target;     // 当前事务目标值
    uint8_t attempts;    // 成功提交到邮箱的次数
} txn_record_t;

static osThreadId_t can_recieve_task_handle;
static osThreadId_t log_task_handle;
static osThreadId_t key_task_handle;
static osThreadId_t can_proto_task_handle;
static osThreadId_t history_task_handle;
static osThreadId_t ui_task_handle;

osMessageQueueId_t g_can_proto_reqeust_q = NULL; // can事务接收请求队列
static osMessageQueueId_t history_q;
static osMessageQueueId_t imu_history_q;
static osMessageQueueId_t history_view_request_q;
static osMessageQueueId_t history_view_result_q;
static uint32_t history_drop_count;

static can_ack_t g_ack;

static osSemaphoreId_t g_can_pending;
static osSemaphoreId_t g_can_proto_pending;

static uint8_t g_error_code;
static can_cmd_t g_last_cmd; // 最近一次发送的can命令
static uint8_t g_can_proto_attempt;
static uint8_t g_on_attempt;
static uint32_t g_tx_done_at;
static txn_record_t g_last_txn;
static can_proto_t g_can_proto_status;

static uint32_t g_can_rx_lost_cnt;

static osEventFlagsId_t watchdog_events;

void App_Watchdog_Report(uint32_t bit);

const osThreadAttr_t log_task_attr = {
    .name = "log_task",
    .stack_size = 128 * 4,
    .priority = (osPriority_t)osPriorityNormal,
};

const osThreadAttr_t key_task_attr = {
    .name = "key_task",
    .stack_size = 128 * 4,
    .priority = (osPriority_t)osPriorityNormal,
};

const osThreadAttr_t can_proto_task_attr = {
    .name = "can_proto_task",
    .stack_size = 128 * 12,
    .priority = (osPriority_t)osPriorityNormal,
};

const osThreadAttr_t history_task_attr = {
    .name = "history_task",
    .stack_size = 128 * 12,
    .priority = (osPriority_t)osPriorityBelowNormal,
};

const osThreadAttr_t ui_task_attr = {
    .name = "ui_task",
    .stack_size = 8192,
    .priority = osPriorityBelowNormal,
};
static void Can_Transaction_Finish(txn_result_t result)
{
    g_last_txn.result = result;          // 保留最终结果
    g_on_attempt = 0;                    // 清除重试标志
    g_can_proto_attempt = 0;             // 清除重试计数
    g_can_proto_status = CAN_PROTO_IDLE; // 允许状态机处理下一笔请求
    Printf("[TXN] seq=%u value=%u attempts=%u result=%u\r\n",
           (unsigned)g_last_txn.seq,      // 事务序号
           (unsigned)g_last_txn.target,   // 该字段实际存的是命令 value（历史命名），不是节点号
           (unsigned)g_last_txn.attempts, // 邮箱提交次数
           (unsigned)g_last_txn.result);  // 最终结果
}

void Log_Task(void *arg)
{
    PrintMsg_t print_msg;
    static uint16_t uart_tx_fail_count;
    if (__HAL_RCC_GET_FLAG(RCC_FLAG_IWDGRST) != RESET)
    {
        Printf("reset caude: IWDG\r\n");
    }
    else
    {
        Printf("reset caude: other\r\n");
    }
    __HAL_RCC_CLEAR_RESET_FLAGS();
    while (1)
    {
        if (osMessageQueueGet(print_queue, &print_msg, 0, osWaitForever) == osOK)
        {
            HAL_StatusTypeDef status = HAL_UART_Transmit(&huart1, (uint8_t *)print_msg.data, strlen(print_msg.data), 200);
            if (status != HAL_OK)
            {
                uart_tx_fail_count++;
            }
        }
    }
}

void Key_Task(void *arg)
{
    static can_cmd_t submit = {
        .source = CAN_PROTO_SOURCE_KEY,
    };
    static uint16_t period = 1000;    /* 起始 1000：节点默认 3000，保证第一次按键就有可见变化 */
    static uint16_t imu_period = 100; /* 起始 100，保证第一次按键就有可见变化 */
    while (1)
    {
        osDelay(10);
        /* 按键是唯一的人机输入通道，失效时其余功能仍正常，必须纳入看护才能发现 */
        App_Watchdog_Report(WATCHDOG_KEY_BIT);
        int8_t keynum = Bsp_Key_Scan();
        if (keynum >= 0)
        {
            Printf("[KEY] ev=%d\r\n", (int)keynum);
        }
        if (keynum == 0)
        {
            submit.cmd = CAN_CMD_SET_LED;
            submit.value = 0x01;
            submit.target = 0;
            if (!Can_Proto_Reqeust(submit))
            {
                Printf("key_task submit fail");
            }
        }
        else if (keynum == 100)
        {
            submit.cmd = CAN_CMD_SET_LED;
            submit.value = 0x00;
            submit.target = 0;
            if (!Can_Proto_Reqeust(submit))
            {
                Printf("key_task submit fail");
            }
        }
        else if (keynum == 1)
        {
            submit.cmd = CAN_CMD_GET_NODE_INFO;
            submit.value = 0x00;
            submit.target = 0;
            if (!Can_Proto_Reqeust(submit))
            {
                Printf("key_task submit fail");
            }
        }
        else if (keynum == 101)
        {
            submit.cmd = CAN_CMD_GET_NODE_INFO;
            submit.value = 0x00;
            submit.target = 1;
            if (!Can_Proto_Reqeust(submit))
            {
                Printf("key_task submit fail");
            }
        }
        else if (keynum == 2)
        {
            submit.cmd = CAN_CMD_SET_SAMPLE_PERIOD;
            submit.target = 0;
            submit.value = period;
            period += 1000;
            if (period > 3000)
            {
                period = 1000;
            }
            if (!Can_Proto_Reqeust(submit))
            {
                Printf("key_task submit fail");
            }
        }
        else if (keynum == 102)
        {
            submit.cmd = CAN_CMD_SET_SAMPLE_PERIOD;
            submit.value = imu_period;
            imu_period = (imu_period == 500) ? 100 : (imu_period == 100 ? 200 : 500);
            submit.target = 1;
            if (!Can_Proto_Reqeust(submit))
            {
                Printf("key_task submit fail");
            }
        }
    }
}

void Can_Proto_Task(void *arg)
{
    static can_cmd_t submit;

    static uint8_t data[8];

    static Msg_Rx_t msg_rx;

    static uint32_t last_node_onlinecheck = 0;

    CAN_TxHeaderTypeDef header = Build_Can_Std_Header(0x01);

    static uint16_t cmd_seq;

    static uint32_t mailbox;

    static can_tx_t can_tx;

    static temp_humi_t t_h_data;

    app_config_t config = {0};

    App_Config_Get(&config);

    static node_info_t snapshot[2];
    uint32_t last_imu_save_ms = HAL_GetTick() - IMU_HISTORY_INTERVAL_MS;
    while (1)
    {
        osDelay(10);
        if (osMessageQueueGet(can_rx_q, &msg_rx, 0, 20) == osOK)
        {
            if (msg_rx.header.IDE != CAN_ID_STD ||
                msg_rx.header.RTR != CAN_RTR_DATA)
            {
                goto enter_state_machine;
            }
            if (msg_rx.header.StdId == TEMP_HUMI_HEARTBEAT_CAN_ID || msg_rx.header.StdId == MPU6050_HEARTBEAT_CAN_ID) // 心跳帧
            {
                if (msg_rx.header.DLC != 1)
                {
                    goto enter_state_machine;
                }
                On_Heartbeat(msg_rx.header.StdId, msg_rx.data[0]); // 心跳数据收到 0x00表示正常
            }
            else if (msg_rx.header.StdId == TEMP_HUMI_CAN_ID) // 温湿度样本帧
            {
                if (msg_rx.header.DLC != 8)
                {
                    goto enter_state_machine;
                }
                Node_GetSnapshot(snapshot);
                if (snapshot[0].online && !snapshot[0].sensor_fault)
                {
                    if (!On_Temp_Humi(msg_rx.data, &t_h_data))
                    {
                        goto enter_state_machine;
                    }
                    (void)Node_UpdateMeasurement(t_h_data, HAL_GetTick());

                    goto enter_state_machine;
                }
            }
            else if (msg_rx.header.StdId == MPU6050_ACCEL_CAN_ID || msg_rx.header.StdId == MPU6050_GYRO_CAN_ID) // mpu6050样本帧
            {
                if (msg_rx.header.DLC != 8)
                {
                    goto enter_state_machine;
                }
                if (On_Imu_Part(msg_rx.header.StdId, msg_rx.data, HAL_GetTick()))
                {
                    Node_GetSnapshot(snapshot);
                    const int16_t *accel = snapshot[1].sample.imu.accel;
                    const int16_t *gyro = snapshot[1].sample.imu.gyro;
                    uint32_t received_at_ms = snapshot[1].last_measurement_rx_ms;
                    if (imu_history_q != NULL && received_at_ms - last_imu_save_ms >= IMU_HISTORY_INTERVAL_MS)
                    {
                        imu_history_record_t sample = {0};
                        sample.received_at_ms = received_at_ms;
                        sample.sample_seq = snapshot[1].last_sample_seq;
                        memcpy(sample.accel, accel, sizeof(sample.accel));
                        memcpy(sample.gyro, gyro, sizeof(sample.gyro));
                        last_imu_save_ms = received_at_ms;
                        if (osMessageQueuePut(imu_history_q, &sample, 0U, 0U) != osOK)
                        {
                            Printf("IMU history queue full\r\n");
                        }
                    }
                }
            }
            else if ((g_can_proto_status == CAN_PROTO_WAIT_ACK || g_can_proto_status == CAN_PROTO_WAIT_TX) &&
                     msg_rx.header.StdId == ((g_last_cmd.target == 1U) ? ACK_CAN_ID_IMU : ACK_CAN_ID_TEMP))
            {
                if (On_Ack(msg_rx.data, &g_ack))
                {

                    if (g_ack.cmd == g_last_cmd.cmd &&
                        g_ack.cmd_seq == g_last_cmd.cmd_seq)
                    {
                        if (g_last_cmd.cmd == CAN_CMD_SET_LED && g_ack.result == 0x01 && g_ack.value == g_last_cmd.value)
                        {
                            Printf("[ACK] led ok value=%u\r\n", g_ack.value);
                            Can_Transaction_Finish(TXN_SUCCESS);
                            goto enter_state_machine;
                        }
                        else if (g_last_cmd.cmd == CAN_CMD_SET_LED && g_ack.result == 0xFF) // 当前事务被节点明确拒绝
                        {
                            Printf("[ACK] rejected\r\n"); // 输出拒绝结果
                            Can_Transaction_Finish(TXN_REJECTED);
                            goto enter_state_machine; // 本轮立即执行清理
                        }
                        else if (g_last_cmd.cmd == CAN_CMD_GET_NODE_INFO && g_ack.result == 0x01)
                        {
                            Printf("[ACK] query period=%u\r\n", g_ack.value);
                            Can_Transaction_Finish(TXN_SUCCESS);
                            goto enter_state_machine; // 本轮立即执行清理
                        }
                        else if (g_last_cmd.cmd == CAN_CMD_GET_NODE_INFO && g_ack.result == 0xFF)
                        {
                            Can_Transaction_Finish(TXN_REJECTED);
                            goto enter_state_machine; // 本轮立即执行清理
                        }
                        else if (g_last_cmd.cmd == CAN_CMD_SET_SAMPLE_PERIOD && g_ack.result == 0x01 && g_ack.value == g_last_cmd.value)
                        {
                            Printf("[ACK] set period=%u\r\n", g_ack.value);
                            Can_Transaction_Finish(TXN_SUCCESS);
                            goto enter_state_machine; // 本轮立即执行清理
                        }
                        else if (g_last_cmd.cmd == CAN_CMD_SET_SAMPLE_PERIOD && g_ack.result == 0xFF)
                        {
                            Can_Transaction_Finish(TXN_REJECTED);
                            goto enter_state_machine; // 本轮立即执行清理
                        }
                    }
                }
            }
            else
            {
                Printf("recieve data error\r\n"); // 输出拒绝结果
                g_can_rx_lost_cnt++;
            }
        }

    enter_state_machine:

        if (g_can_proto_status == CAN_PROTO_IDLE && osMessageQueueGet(g_can_proto_reqeust_q, &submit, 0, 0) == osOK)
        {
            g_can_proto_status = CAN_PROTO_SEND;
        }
        switch (g_can_proto_status)
        {
        case CAN_PROTO_SEND: {
            can_cmd_t cmd = {
                .cmd = submit.cmd,
                .value = submit.value,
                .source = submit.source,
                .now_ms = HAL_GetTick(),
                .target = submit.target,
            };

            if (g_on_attempt == 1)
            {
                cmd.cmd_seq = g_last_cmd.cmd_seq;
            }
            else
            {
                cmd.cmd_seq = cmd_seq++;
                g_last_txn.result = TXN_PENDING;
                g_last_txn.seq = cmd.cmd_seq;
                g_last_txn.target = cmd.value;
                g_last_txn.attempts = 0;
            }
            g_last_cmd = cmd;
            Can_Cmd_Pack(cmd, data);

            header.StdId = (g_last_cmd.target == 1U) ? CMD_CAN_ID_IMU : CMD_CAN_ID_TEMP;

            if (Bsp_Can_Send(&hcan1, &header, data, &mailbox))
            {
                g_last_txn.attempts++;

                if (g_on_attempt == 0)
                {
                    g_last_cmd.cmd_seq = cmd_seq - 1;
                }
                g_last_cmd.value = cmd.value;
                g_last_cmd.now_ms = cmd.now_ms;
                /* 用 g_last_cmd.cmd_seq 而非 cmd_seq-1：重试时序号不递增，用 cmd_seq-1 会打错 */
                Printf("[CMD] tx op=%02X seq=%u value=%u target=%u\r\n",
                       (unsigned)g_last_cmd.cmd, (unsigned)g_last_cmd.cmd_seq,
                       (unsigned)g_last_cmd.value, (unsigned)g_last_cmd.target);
                g_can_proto_status = CAN_PROTO_WAIT_TX;
            }
            else
            {
                Can_Transaction_Finish(g_last_txn.attempts == 0 ? TXN_SUBMIT_FAILED : TXN_UNCONFIRMED);
            }

            break;
        }
        case CAN_PROTO_WAIT_TX: {
            Can_Get_Tx_Done(&can_tx);
            if (can_tx.is_tx_done == 1)
            {
                g_tx_done_at = can_tx.tx_done_at;
                g_can_proto_status = CAN_PROTO_WAIT_ACK;
            }
            else if (HAL_GetTick() - g_last_cmd.now_ms >= 100)
            {
                Can_Transaction_Finish(TXN_UNCONFIRMED);
                if (HAL_CAN_IsTxMessagePending(&hcan1, mailbox) == 1)
                {
                    if (HAL_CAN_AbortTxRequest(&hcan1, mailbox) != HAL_OK)
                    {
                    }
                }
            }
            break;
        }
        case CAN_PROTO_WAIT_ACK: {
            if (HAL_GetTick() - g_tx_done_at >= 300)
            {
                g_can_proto_status = CAN_PROTO_ACK_TIMEOUT;
            }
            break;
        }
        case CAN_PROTO_ACK_TIMEOUT: {
            if (g_can_proto_attempt >= 2)
            {
                Can_Transaction_Finish(TXN_UNCONFIRMED);
            }
            else
            {
                g_can_proto_attempt++;
                g_can_proto_status = CAN_PROTO_SEND;
                g_on_attempt = 1;
            }

            break;
        }
        default:
            break;
        }
        if (HAL_GetTick() - last_node_onlinecheck >= 1000)
        {
            last_node_onlinecheck += 1000;
            Node_CheckOnline();
        }
        App_Watchdog_Report(WATCHDOG_CAN_BIT);
    }
}

void History_Task(void *arg)
{
    static history_sample_t sample;
    static history_record_t history_record[5];
    bool imu_ready = false;
    bool imu_can_format = false;
    if (imu_history_q == NULL)
    {
        Printf("IMU history unavailable: queue not created\r\n");
    }
    else
    {
        uint32_t problem_addr = 0U;
        imu_history_init_t result = Imu_History_Init(&problem_addr);
        imu_ready = result == IMU_HISTORY_INIT_OK;
        imu_can_format = result == IMU_HISTORY_INIT_UNRECOGNIZED;
        if (!imu_ready)
        {
            const char *reason = result == IMU_HISTORY_INIT_READ_FAILED ? "Flash read failed" : "unrecognized sector";
            Printf("IMU history unavailable: %s at 0x%08lX\r\n", reason, (unsigned long)problem_addr);
        }
    }
    bool ready = History_Store_Init();
    if (!ready)
    {
        uint32_t jedec_id = 0;
        uint8_t status1 = 0;
        bool id_ok = Bsp_Flash_ReadId(&jedec_id);
        bool status_ok = Bsp_Flash_ReadStatus1(&status1);
        Printf("history flash probe id_ok=%u id=0x%06lX sr1_ok=%u sr1=0x%02X\r\n",
               (unsigned)id_ok, (unsigned long)jedec_id,
               (unsigned)status_ok, (unsigned)status1);
        Printf("history init failed\r\n");
    }
    else
    {
        uint16_t count = History_Store_GetLatest(history_record, 5);
        for (uint8_t i = 0; i < count; i++)
        {
            Printf("record_seq = %u sample_seq = %u humi=%d.%d%% temp=%d.%d C\r\n",
                   history_record[i].record_seq,
                   history_record[i].sample.sample_seq,
                   history_record[i].sample.humi / 10,
                   history_record[i].sample.humi % 10,
                   history_record[i].sample.temp / 10,
                   history_record[i].sample.temp % 10);
        }
    }
    while (1)
    {
        App_Watchdog_Report(WATCHDOG_HISTORY_BIT);

        imu_history_record_t imu_sample;
        if (imu_history_q != NULL && osMessageQueueGet(imu_history_q, &imu_sample, NULL, 0U) == osOK &&
            imu_ready && !Imu_History_Append(&imu_sample))
        {
            imu_ready = false;
            Printf("IMU history write failed\r\n");
        }

        history_view_request_t request;
        if (history_view_request_q != NULL && history_view_result_q != NULL &&
            osMessageQueueGet(history_view_request_q, &request, NULL, 0) == osOK)
        {
            history_view_t view = {0};
            if (request == HISTORY_VIEW_REQUEST_FORMAT)
            {
                ready = History_Store_Format();
            }
            else if (request == HISTORY_VIEW_REQUEST_FORMAT_IMU && imu_can_format)
            {
                uint32_t problem_addr = 0U;
                Printf("IMU history format start\r\n");
                imu_ready = Imu_History_Format(&problem_addr);
                imu_can_format = !imu_ready;
                if (imu_ready)
                {
                    Printf("IMU history format done; ready: empty\r\n");
                }
                else
                {
                    Printf("IMU history format failed at 0x%08lX\r\n", (unsigned long)problem_addr);
                }
            }
            view.request = request;
            bool is_imu = request == HISTORY_VIEW_REQUEST_READ_IMU || request == HISTORY_VIEW_REQUEST_FORMAT_IMU;
            view.ready = is_imu ? imu_ready : ready;
            view.can_format_imu = is_imu && imu_can_format;
            if (view.ready)
            {
                view.count = is_imu ? Imu_History_GetLatest(view.records.imu) : History_Store_GetLatest(view.records.env, HISTORY_VIEW_CAPACITY);
            }

            history_view_t stale_view;
            (void)osMessageQueueGet(history_view_result_q, &stale_view, NULL, 0);
            if (osMessageQueuePut(history_view_result_q, &view, 0, 0) != osOK)
            {
                Printf("history view result queue full\r\n");
            }
        }

        if (osMessageQueueGet(history_q, &sample, 0, 20) == osOK)
        {
            if (!ready)
            {
                continue;
            }
            if (History_Store_Append(&sample))
            {
                Printf("history saved\r\n");
            }
            else
            {
                Printf("history append failed/full\r\n");
            }
            Printf("new sample seq=0x%04x humi=%d.%d%% temp=%d.%d C\r\n",
                   sample.sample_seq,
                   sample.humi / 10,
                   sample.humi % 10,
                   sample.temp / 10,
                   sample.temp % 10);
        }
    }
}

bool History_View_Request(void)
{
    history_view_request_t request = HISTORY_VIEW_REQUEST_READ;
    return history_view_request_q != NULL &&
           osMessageQueuePut(history_view_request_q, &request, 0, 0) == osOK;
}

bool History_View_RequestImu(void)
{
    history_view_request_t request = HISTORY_VIEW_REQUEST_READ_IMU;
    return history_view_request_q != NULL &&
           osMessageQueuePut(history_view_request_q, &request, 0, 0) == osOK;
}

bool History_View_Format(void)
{
    history_view_request_t request = HISTORY_VIEW_REQUEST_FORMAT;
    return history_view_request_q != NULL &&
           osMessageQueuePut(history_view_request_q, &request, 0, 0) == osOK;
}

bool History_View_FormatImu(void)
{
    history_view_request_t request = HISTORY_VIEW_REQUEST_FORMAT_IMU;
    return history_view_request_q != NULL && history_view_result_q != NULL &&
           osMessageQueuePut(history_view_request_q, &request, 0, 0) == osOK;
}

bool History_View_Poll(history_view_t *view)
{
    return view != NULL && history_view_result_q != NULL &&
           osMessageQueueGet(history_view_result_q, view, NULL, 0) == osOK;
}

void APP_Init(void)
{
    LED_Init();
    Bsp_Key_Init();
    if (Bsp_Uart1_Init() != 1)
    {
        Boot_Fail(ERR_LOG_INIT);
    }
    Log_LED_ON();
    if (Bsp_Can_Init() != 1)
    {
        Boot_Fail(ERR_CAN_INIT);
    }
    app_config_t stored = {0};
    App_Config_InitDefaults();
    if (Config_Store_Load(&stored))
    {
        App_Config_Apply(&stored);
    }
}

static void Lv_Log_Print(lv_log_level_t level, const char *message)
{
    LV_UNUSED(level);
    Printf("LVGL %s", message);
}

static void UI_Task(void *arg)
{
    /* LCD 初始化失败：打印原因，退出当前任务 */
    if (!Bsp_Lcd_Init())
    {
        Printf("lcd init failed\r\n");
        osThreadExit();
    }

    lv_init();
    lv_log_register_print_cb(Lv_Log_Print);
    Lv_Port_Tick_Init();
    Lv_Port_Disp_Init();
    if (!Lv_Port_Indev_Init())
    {
        Printf("lvgl touch input init failed\r\n");
    }

    Printf("ui home create start\r\n");
    UI_Home_Create();
    lv_mem_monitor_t lv_mem = {0};
    lv_mem_monitor(&lv_mem);
    Printf("ui home create done LVGL_free=%lu\r\n",
           (unsigned long)lv_mem.free_size);
    UI_Home_Update();
    lv_obj_invalidate(lv_screen_active());
    Printf("ui force first refresh start\r\n");
    lv_refr_now(NULL);
    Printf("ui force first refresh done\r\n");

    uint32_t last_update_ms = HAL_GetTick();
    uint32_t last_resource_report_ms = last_update_ms;
    while (1)
    {
        if (HAL_GetTick() - last_update_ms >= 200)
        {
            last_update_ms += 200;
            UI_Home_Update();
        }
        if (HAL_GetTick() - last_resource_report_ms >= 10000U)
        {
            last_resource_report_ms = HAL_GetTick();
            lv_mem_monitor_t lv_mem = {0};
            lv_mem_monitor(&lv_mem);
            Printf("memory heap=%lu min=%lu UI_stack_free=%lu LVGL_free=%lu\r\n",
                   (unsigned long)xPortGetFreeHeapSize(),
                   (unsigned long)xPortGetMinimumEverFreeHeapSize(),
                   (unsigned long)(uxTaskGetStackHighWaterMark(NULL) * sizeof(StackType_t)),
                   (unsigned long)lv_mem.free_size);
        }
        lv_timer_handler();
        App_Watchdog_Report(WATCHDOG_UI_BIT);
        osDelay(5);
    }
}

void App_Watchdog_Report(uint32_t bit)
{
    if (watchdog_events != NULL)
    {
        osEventFlagsSet(watchdog_events, bit);
    }
}

void App_Watchdog_Check(void)
{
    if (watchdog_events == NULL)
    {
        return;
    }
    uint32_t flags = osEventFlagsWait(watchdog_events, WATCHDOG_ALL_BITS, osFlagsWaitAll, 0);

    if ((flags & osFlagsError) != 0U)
    {
        return;
    }
    if ((flags & WATCHDOG_ALL_BITS) == WATCHDOG_ALL_BITS)
    {
        HAL_IWDG_Refresh(&hiwdg);
    }
}

void APP_Task_Start(void)
{
    watchdog_events = osEventFlagsNew(NULL);
    if (watchdog_events == NULL)
    {
        Boot_Fail(ERR_WATCHDOG_INIT);
    }

    g_can_pending = osSemaphoreNew(1, 0, NULL);

    g_can_proto_pending = osSemaphoreNew(1, 1, NULL);

    g_can_proto_reqeust_q = osMessageQueueNew(5, sizeof(can_cmd_t), NULL);

    history_q = osMessageQueueNew(4, sizeof(history_sample_t), NULL);
    imu_history_q = osMessageQueueNew(2, sizeof(imu_history_record_t), NULL);
    history_view_request_q = osMessageQueueNew(1, sizeof(history_view_request_t), NULL);
    history_view_result_q = osMessageQueueNew(1, sizeof(history_view_t), NULL);
    if (history_view_request_q == NULL || history_view_result_q == NULL)
    {
        Printf("history view queue create fail\r\n");
    }
    if (history_q != NULL)
    {
        history_task_handle = osThreadNew(History_Task, NULL, &history_task_attr);
        if (history_task_handle == NULL)
        {
            osMessageQueueDelete(history_q);
            history_q = NULL;
            Printf("history_task create fail");
        }
    }
    else
    {
        Printf("history queue create fail\r\n");
    }

    if (history_task_handle == NULL && imu_history_q != NULL)
    {
        osMessageQueueDelete(imu_history_q);
        imu_history_q = NULL;
    }

    log_task_handle = osThreadNew(Log_Task, NULL, &log_task_attr);
    if (log_task_handle == NULL)
    {
        Printf("log_task create fail");
    }

    key_task_handle = osThreadNew(Key_Task, NULL, &key_task_attr);
    if (key_task_handle == NULL)
    {
        Printf("key_task create fail");
    }

    can_proto_task_handle = osThreadNew(Can_Proto_Task, NULL, &can_proto_task_attr);
    if (can_proto_task_handle == NULL)
    {
        Printf("can_proto_task create fail");
    }
    ui_task_handle = osThreadNew(UI_Task, NULL, &ui_task_attr);
    if (ui_task_handle == NULL)
    {
        Printf("ui_task create fail\r\n");
    }
}

void Boot_Fail(uint8_t error_code)
{
    g_error_code = error_code;
    /* 保存错误码到调试器可观察的变量;
    设置一个固定的错误 LED 状态; */
    Error_Handler(); /* 停在这里 */
}
