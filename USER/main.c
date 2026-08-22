/**
 * @file    main.c
 * @brief   FreeRTOS application for STM32F407 + BQ76920 BMS.
 */

#include "stm32f4xx.h"
#include "stm32f4xx_iwdg.h"

#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include "Bluetooth.h"
#include "BQ76920.h"
#include "BQ76920_Reg.h"
#include "Delay.h"
#include "DMA.h"
#include "LED.h"
#include "MY_hanshu.h"
#include "MyI2C.h"
#include "Serial.h"
#include "network.h"

#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define CONTROL_TASK_PRIORITY       5U
#define SOC_TASK_PRIORITY           4U
#define COMM_TASK_PRIORITY          3U
#define HEALTH_TASK_PRIORITY        2U
#define AI_TASK_PRIORITY            1U

#define CONTROL_STACK_WORDS         768U
#define SOC_STACK_WORDS             384U
#define COMM_STACK_WORDS            640U
#define HEALTH_STACK_WORDS          256U
#define AI_STACK_WORDS              1536U

#define CONTROL_POLL_PERIOD_MS      50U
#define MEASUREMENT_PERIOD_MS       250U
#define TEMPERATURE_PERIOD_MS       2000U
#define COMM_PERIOD_MS              10U
#define TELEMETRY_PERIOD_MS         1000U
#define HEALTH_PERIOD_MS            500U
#define STACK_CHECK_PERIOD_MS       5000U
#define AI_PERIOD_MS                1000U
#define CONTROL_HEARTBEAT_LIMIT_MS  1500U
#define COMM_HEARTBEAT_LIMIT_MS     3000U
#define STACK_WARNING_WORDS         64U

#define BQ_FAILURE_LIMIT            3U
#define BQ_INIT_RETRY_COUNT         5U
#define CELL_STALE_LIMIT_MS         1000U
#define TEMP_STALE_LIMIT_MS         6000U
#define CURRENT_STALE_LIMIT_MS      1000U

#define COMMAND_BUFFER_SIZE         64U
#define CONTROL_QUEUE_LENGTH        8U
#define CC_QUEUE_LENGTH             4U

#define BMS_VALID_CELLS             (1UL << 0)
#define BMS_VALID_TEMPERATURE       (1UL << 1)
#define BMS_VALID_CURRENT           (1UL << 2)

#define BAT_CAPACITY_AH             2.0f
#define CC_TRIM                     0.9900f

typedef enum
{
    BMS_COMMAND_DSG_ON = 0,
    BMS_COMMAND_DSG_OFF,
    BMS_COMMAND_CHG_ON,
    BMS_COMMAND_CHG_OFF,
    BMS_COMMAND_RESET_AUTO
} BmsControlCommand;

typedef enum
{
    BMS_MODE_AUTO = 0,
    BMS_MODE_MANUAL,
    BMS_MODE_FAULT_LOCKOUT
} BmsMode;

typedef struct
{
    uint32_t sequence;
    TickType_t tick;
    float current_a;
} BmsCcSample;

typedef struct
{
    uint16_t cell_mv[5];
    float temperature_c;
    float current_a;
    float charge_ah;
    float discharge_ah;
    float soc_percent;
    float ai_soc;
    uint32_t valid_bits;
    uint32_t cc_sequence;
    uint8_t sys_ctrl2;
    uint8_t balance_cell;
    float balance_time_s;
    uint8_t manual_mode;
    uint8_t ai_valid;
} BmsStatusSnapshot;

/* Protection state referenced by MY_hanshu.c. */
uint8_t OV_Flag;
uint8_t UV_Flag;
uint8_t OT_Flag;
uint8_t UT_Flag;
uint8_t CHG_Flag;

uint16_t fault_cnt_ov;
uint16_t fault_cnt_uv;
uint16_t fault_cnt_ot;
uint16_t fault_cnt_ut;
uint16_t fault_cnt_scd;
uint16_t fault_cnt_ocd;
uint16_t fault_cnt_xready;

uint16_t g_cache_v1;
uint16_t g_cache_v2;
uint16_t g_cache_v3;
uint16_t g_cache_v4;
uint16_t g_cache_v5;
float g_cache_temp;
float g_current;

float charge_Ah;
float discharge_Ah;
float g_net_Ah;
float soc = 100.0f;

static float s_soc_initial = 100.0f;
static uint8_t s_soc_from_ocv;
static BmsMode s_bms_mode;
static uint8_t s_sys_ctrl2_cache;
static uint32_t s_valid_bits;
static uint32_t s_cc_sequence;
static uint32_t s_cc_queue_drop_count;
static uint32_t s_stack_warning_mask;
static uint8_t s_scd_ocd_recovered;
static uint8_t s_bq_consecutive_failures;
static uint8_t s_afe_initialized;
static uint8_t s_cell_consecutive_failures;
static uint8_t s_temp_consecutive_failures;
static uint32_t s_bq_failure_count;
static TickType_t s_cell_last_valid_tick;
static TickType_t s_temp_last_valid_tick;
static TickType_t s_current_last_valid_tick;
static const char *s_lockout_reason;

static volatile TickType_t s_control_heartbeat;
static volatile TickType_t s_comm_heartbeat;

volatile const char *g_bms_assert_file;
volatile int g_bms_assert_line;

static QueueHandle_t s_control_queue;
static StaticQueue_t s_control_queue_control;
static uint8_t s_control_queue_storage[CONTROL_QUEUE_LENGTH *
                                       sizeof(BmsControlCommand)];

static QueueHandle_t s_cc_queue;
static StaticQueue_t s_cc_queue_control;
static uint8_t s_cc_queue_storage[CC_QUEUE_LENGTH * sizeof(BmsCcSample)];

static TaskHandle_t s_control_task_handle;
static TaskHandle_t s_soc_task_handle;
static TaskHandle_t s_comm_task_handle;
static TaskHandle_t s_health_task_handle;
static TaskHandle_t s_ai_task_handle;

static StaticTask_t s_control_task_control;
static StaticTask_t s_soc_task_control;
static StaticTask_t s_comm_task_control;
static StaticTask_t s_health_task_control;
static StaticTask_t s_ai_task_control;

static StackType_t s_control_stack[CONTROL_STACK_WORDS];
static StackType_t s_soc_stack[SOC_STACK_WORDS];
static StackType_t s_comm_stack[COMM_STACK_WORDS];
static StackType_t s_health_stack[HEALTH_STACK_WORDS];
static StackType_t s_ai_stack[AI_STACK_WORDS];

/* ST Edge AI state. */
STAI_NETWORK_CONTEXT_DECLARE(s_network_context, STAI_NETWORK_CONTEXT_SIZE);
static STAI_ALIGNED(8) uint8_t s_ai_activations[STAI_NETWORK_ACTIVATIONS_SIZE];
static float s_ai_input_buffer[50][3];
static uint8_t s_ai_buffer_index;
static uint8_t s_ai_buffer_full;
static float s_ai_soc;
static uint8_t s_ai_valid;
static uint8_t s_ai_initialized;

static void BmsControlTask(void *argument);
static void SocTask(void *argument);
static void CommTask(void *argument);
static void HealthTask(void *argument);
static void AiTask(void *argument);

static void HardwareInit(void);
static void CreateRtosObjects(void);
static void WatchdogInit(void);
static uint8_t PollSysStat(void);
static void PublishCcSample(float current_a);
static uint8_t ReadCellMeasurements(void);
static void ReadTemperature(void);
static void RunProtectionAndBalancing(uint8_t cell_sample_updated);
static void ApplyMosState(void);
static void RefreshDataValidity(TickType_t now);
static void NoteBqCommunicationResult(uint8_t success);
static void ProcessControlQueue(void);
static void ProcessCommand(char *command);
static void ProcessRxByte(uint8_t byte, char *buffer, uint8_t *index);
static void PrintAllStatus(void);
static void CopyStatusSnapshot(BmsStatusSnapshot *snapshot);
static void CheckTaskStack(TaskHandle_t task, const char *name,
                           uint32_t warning_bit);
static float OcvToSoc(float cell_mv);
static uint8_t AiInit(void);
static void AiFeedAndInfer(float voltage_mv, float current_a,
                           float temperature_c);

void Bms_RequestFaultLockout(const char *reason);

static void HardwareInit(void)
{
    uint8_t register_error = 0U;
    uint8_t sys_stat = 0U;
    uint8_t attempt;

    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_4);
    delay_init(168U);

    Serial_Init();
    Bluetooth_Init();
    MyI2C_Init();
    LED_Init();
    WatchdogInit();
    Delay_ms(10U);

    for (attempt = 0U; attempt < BQ_INIT_RETRY_COUNT; attempt++)
    {
        if (BQ76920_Init(&register_error) == 0U)
        {
            break;
        }
        Serial_Printf("BQ76920 init retry, error=0x%02X\r\n",
                      register_error);
        IWDG_ReloadCounter();
        Delay_ms(500U);
    }

    if (attempt >= BQ_INIT_RETRY_COUNT)
    {
        Bms_RequestFaultLockout("BQ76920 startup failed");
        Serial_Printf("RTOS diagnostic mode; repair hardware and reset\r\n");
        return;
    }

    if (BQ76920_ReadReg(BQ76920_SYS_STAT, &sys_stat) == 0U)
    {
        Bms_RequestFaultLockout("initial SYS_STAT read failed");
        return;
    }
    if (((sys_stat & 0x9FU) != 0U) &&
        (BQ76920_WriteReg(BQ76920_SYS_STAT,
                          (uint8_t)(sys_stat & 0x9FU)) == 0U))
    {
        Bms_RequestFaultLockout("initial SYS_STAT clear failed");
        return;
    }

    if (Disable_FETs() != 0U)
    {
        Bms_RequestFaultLockout("initial FET shutdown failed");
        return;
    }

    s_afe_initialized = 1U;
    Serial_Printf("BQ76920 initialized\r\n");
    Serial_Printf("FETs held off until sensor validation\r\n");
    Serial_Printf("Commands: 1=Status 2/3=DSG 4/5=CHG 6=AUTO reset 7=AI\r\n");
}

static void CreateRtosObjects(void)
{
    s_control_queue = xQueueCreateStatic(CONTROL_QUEUE_LENGTH,
                                         sizeof(BmsControlCommand),
                                         s_control_queue_storage,
                                         &s_control_queue_control);
    s_cc_queue = xQueueCreateStatic(CC_QUEUE_LENGTH,
                                    sizeof(BmsCcSample),
                                    s_cc_queue_storage,
                                    &s_cc_queue_control);

    configASSERT(s_control_queue != NULL);
    configASSERT(s_cc_queue != NULL);

    vQueueAddToRegistry(s_control_queue, "BmsControlQ");
    vQueueAddToRegistry(s_cc_queue, "BmsCcQ");

    s_control_task_handle = xTaskCreateStatic(BmsControlTask,
                                              "BmsControl",
                                              CONTROL_STACK_WORDS,
                                              NULL,
                                              CONTROL_TASK_PRIORITY,
                                              s_control_stack,
                                              &s_control_task_control);
    s_soc_task_handle = xTaskCreateStatic(SocTask,
                                          "Soc",
                                          SOC_STACK_WORDS,
                                          NULL,
                                          SOC_TASK_PRIORITY,
                                          s_soc_stack,
                                          &s_soc_task_control);
    s_comm_task_handle = xTaskCreateStatic(CommTask,
                                           "Comm",
                                           COMM_STACK_WORDS,
                                           NULL,
                                           COMM_TASK_PRIORITY,
                                           s_comm_stack,
                                           &s_comm_task_control);
    s_health_task_handle = xTaskCreateStatic(HealthTask,
                                             "Health",
                                             HEALTH_STACK_WORDS,
                                             NULL,
                                             HEALTH_TASK_PRIORITY,
                                             s_health_stack,
                                             &s_health_task_control);
    s_ai_task_handle = xTaskCreateStatic(AiTask,
                                         "AI",
                                         AI_STACK_WORDS,
                                         NULL,
                                         AI_TASK_PRIORITY,
                                         s_ai_stack,
                                         &s_ai_task_control);

    configASSERT(s_control_task_handle != NULL);
    configASSERT(s_soc_task_handle != NULL);
    configASSERT(s_comm_task_handle != NULL);
    configASSERT(s_health_task_handle != NULL);
    configASSERT(s_ai_task_handle != NULL);

}

static void WatchdogInit(void)
{
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_256);
    IWDG_SetReload(500U);
    IWDG_ReloadCounter();
    IWDG_Enable();
}

int main(void)
{
    HardwareInit();
    CreateRtosObjects();

    vTaskStartScheduler();

    vBmsAssertCalled(__FILE__, __LINE__);
    return 0;
}

static void BmsControlTask(void *argument)
{
    TickType_t last_wake;
    TickType_t last_measurement;
    TickType_t last_temperature;

    (void)argument;

    last_wake = xTaskGetTickCount();
    last_measurement = last_wake - pdMS_TO_TICKS(MEASUREMENT_PERIOD_MS);
    last_temperature = last_wake - pdMS_TO_TICKS(TEMPERATURE_PERIOD_MS);

    for (;;)
    {
        TickType_t now = xTaskGetTickCount();
        uint8_t cell_sample_updated = 0U;

        if (s_afe_initialized == 0U)
        {
            s_control_heartbeat = now;
            vTaskDelayUntil(&last_wake,
                            pdMS_TO_TICKS(CONTROL_POLL_PERIOD_MS));
            continue;
        }

        (void)PollSysStat();
        ProcessControlQueue();

        if ((now - last_measurement) >=
            pdMS_TO_TICKS(MEASUREMENT_PERIOD_MS))
        {
            last_measurement = now;
            cell_sample_updated = ReadCellMeasurements();
        }

        if ((now - last_temperature) >=
            pdMS_TO_TICKS(TEMPERATURE_PERIOD_MS))
        {
            last_temperature = now;
            ReadTemperature();
        }

        RefreshDataValidity(now);
        RunProtectionAndBalancing(cell_sample_updated);

        s_control_heartbeat = xTaskGetTickCount();
        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(CONTROL_POLL_PERIOD_MS));
    }
}

static void SocTask(void *argument)
{
    BmsCcSample sample;
    uint32_t last_sequence = 0U;
    TickType_t last_sample_tick = 0U;

    (void)argument;

    for (;;)
    {
        if (xQueueReceive(s_cc_queue, &sample, portMAX_DELAY) == pdPASS)
        {
            float delta_ah;
            TickType_t elapsed_ticks;

            if ((last_sequence != 0U) &&
                (sample.sequence != (last_sequence + 1U)))
            {
                Serial_Printf("[SOC] missed CC sample: last=%lu now=%lu\r\n",
                              (unsigned long)last_sequence,
                              (unsigned long)sample.sequence);
            }
            last_sequence = sample.sequence;

            if (s_soc_from_ocv == 0U)
            {
                uint32_t valid_bits;
                uint16_t v1;
                uint16_t v2;
                uint16_t v3;
                uint16_t v4;
                uint16_t v5;

                taskENTER_CRITICAL();
                valid_bits = s_valid_bits;
                v1 = g_cache_v1;
                v2 = g_cache_v2;
                v3 = g_cache_v3;
                v4 = g_cache_v4;
                v5 = g_cache_v5;
                taskEXIT_CRITICAL();

                if ((valid_bits & BMS_VALID_CELLS) == 0U)
                {
                    continue;
                }

                s_soc_initial = OcvToSoc((float)(v1 + v2 + v3 + v4 + v5) /
                                         5.0f);

                taskENTER_CRITICAL();
                soc = s_soc_initial;
                g_net_Ah = 0.0f;
                charge_Ah = 0.0f;
                discharge_Ah = 0.0f;
                s_soc_from_ocv = 1U;
                taskEXIT_CRITICAL();

                Serial_Printf("[SOC] OCV init: SOC=%.1f%%\r\n", soc);
                last_sample_tick = sample.tick;
                continue;
            }

            elapsed_ticks = sample.tick - last_sample_tick;
            last_sample_tick = sample.tick;
            if ((elapsed_ticks == 0U) ||
                (elapsed_ticks > pdMS_TO_TICKS(CURRENT_STALE_LIMIT_MS)))
            {
                Serial_Printf("[SOC] integration gap=%lu ticks; skipped\r\n",
                              (unsigned long)elapsed_ticks);
                continue;
            }

            delta_ah = sample.current_a *
                       ((float)elapsed_ticks /
                        ((float)configTICK_RATE_HZ * 3600.0f));

            taskENTER_CRITICAL();
            g_net_Ah += delta_ah;
            if (delta_ah >= 0.0f)
            {
                charge_Ah += delta_ah;
            }
            else
            {
                discharge_Ah -= delta_ah;
            }

            soc = s_soc_initial + (g_net_Ah / BAT_CAPACITY_AH) * 100.0f;
            if (soc > 100.0f)
            {
                soc = 100.0f;
            }
            else if (soc < 0.0f)
            {
                soc = 0.0f;
            }
            taskEXIT_CRITICAL();

        }
    }
}

static void CommTask(void *argument)
{
    TickType_t last_telemetry;
    uint8_t rx_data[64];
    char serial_buffer[COMMAND_BUFFER_SIZE];
    char bluetooth_buffer[COMMAND_BUFFER_SIZE];
    uint8_t serial_index = 0U;
    uint8_t bluetooth_index = 0U;

    (void)argument;
    DMA_SetCommNotifyTask(xTaskGetCurrentTaskHandle());
    memset(serial_buffer, 0, sizeof(serial_buffer));
    memset(bluetooth_buffer, 0, sizeof(bluetooth_buffer));

    last_telemetry = xTaskGetTickCount();

    for (;;)
    {
        TickType_t now;
        uint16_t received;
        uint16_t index;

        do
        {
            received = Serial_Read(rx_data, (uint16_t)sizeof(rx_data));
            for (index = 0U; index < received; index++)
            {
                ProcessRxByte(rx_data[index], serial_buffer, &serial_index);
            }
        } while (received > 0U);

        do
        {
            received = Bluetooth_Read(rx_data,
                                      (uint16_t)sizeof(rx_data));
            for (index = 0U; index < received; index++)
            {
                ProcessRxByte(rx_data[index], bluetooth_buffer,
                              &bluetooth_index);
            }
        } while (received > 0U);

        now = xTaskGetTickCount();
        if ((now - last_telemetry) >= pdMS_TO_TICKS(TELEMETRY_PERIOD_MS))
        {
            last_telemetry = now;
            PrintAllStatus();
        }

        Serial_ProcessTx();
        Bluetooth_ProcessTx();

        s_comm_heartbeat = xTaskGetTickCount();
        (void)ulTaskNotifyTake(pdTRUE, pdMS_TO_TICKS(COMM_PERIOD_MS));
    }
}

static void HealthTask(void *argument)
{
    TickType_t last_wake;
    TickType_t last_stack_check;

    (void)argument;
    last_wake = xTaskGetTickCount();
    last_stack_check = last_wake;

    for (;;)
    {
        TickType_t now;

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(HEALTH_PERIOD_MS));
        now = xTaskGetTickCount();

        if (((now - s_control_heartbeat) <=
             pdMS_TO_TICKS(CONTROL_HEARTBEAT_LIMIT_MS)) &&
            ((now - s_comm_heartbeat) <=
             pdMS_TO_TICKS(COMM_HEARTBEAT_LIMIT_MS)))
        {
            IWDG_ReloadCounter();
        }

        if ((now - last_stack_check) >=
            pdMS_TO_TICKS(STACK_CHECK_PERIOD_MS))
        {
            last_stack_check = now;
            CheckTaskStack(s_control_task_handle, "BmsControl", 1UL << 0);
            CheckTaskStack(s_soc_task_handle, "Soc", 1UL << 1);
            CheckTaskStack(s_comm_task_handle, "Comm", 1UL << 2);
            CheckTaskStack(s_health_task_handle, "Health", 1UL << 3);
            CheckTaskStack(s_ai_task_handle, "AI", 1UL << 4);
        }
    }
}

static void AiTask(void *argument)
{
    TickType_t last_wake;

    (void)argument;
    s_ai_initialized = AiInit();
    last_wake = xTaskGetTickCount();

    for (;;)
    {
        BmsStatusSnapshot snapshot;

        vTaskDelayUntil(&last_wake, pdMS_TO_TICKS(AI_PERIOD_MS));

        if (s_ai_initialized != 0U)
        {
            CopyStatusSnapshot(&snapshot);
            if ((snapshot.valid_bits &
                 (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE |
                  BMS_VALID_CURRENT)) ==
                (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE |
                 BMS_VALID_CURRENT))
            {
                float average_mv =
                    (float)(snapshot.cell_mv[0] + snapshot.cell_mv[1] +
                            snapshot.cell_mv[2] + snapshot.cell_mv[3] +
                            snapshot.cell_mv[4]) / 5.0f;

                AiFeedAndInfer(average_mv, snapshot.current_a,
                               snapshot.temperature_c);
            }
        }

    }
}

static void PublishCcSample(float current_a)
{
    BmsCcSample sample;

    sample.sequence = ++s_cc_sequence;
    sample.tick = xTaskGetTickCount();
    sample.current_a = current_a;

    taskENTER_CRITICAL();
    g_current = current_a;
    s_valid_bits |= BMS_VALID_CURRENT;
    s_current_last_valid_tick = sample.tick;
    taskEXIT_CRITICAL();

    if (xQueueSend(s_cc_queue, &sample, 0U) != pdPASS)
    {
        s_cc_queue_drop_count++;
    }
}

static uint8_t PollSysStat(void)
{
    uint8_t register_error = 0U;
    uint8_t sys_stat = 0U;
    uint8_t new_stat = 0U;

    if (BQ76920_ReadReg(BQ76920_SYS_STAT, &sys_stat) == 0U)
    {
        NoteBqCommunicationResult(0U);
        return 0U;
    }
    NoteBqCommunicationResult(1U);

    if ((sys_stat & (1U << 7)) != 0U)
    {
        float current = 0.0f;

        if ((CC_A(&current, &register_error) == 0U) &&
            (BQ76920_WriteReg(BQ76920_SYS_STAT, (1U << 7)) != 0U))
        {
            PublishCcSample(current * CC_TRIM);
        }
        else
        {
            NoteBqCommunicationResult(0U);
            Serial_Printf("CC sample error: 0x%02X\r\n", register_error);
        }

        sys_stat &= (uint8_t)~(1U << 7);
    }

    if ((sys_stat & (1U << 5)) != 0U)
    {
        fault_cnt_xready++;
        Serial_Printf("[FAULT] DEVICE_XREADY\r\n");
        Delay_ms(300U);

        if (BQ76920_Init_NoFET_NoCC(&register_error) != 0U)
        {
            Bms_RequestFaultLockout("XREADY init failed");
            return 1U;
        }
        (void)BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFFU);
        Delay_ms(300U);
        (void)BQ76920_ReadReg(BQ76920_SYS_STAT, &new_stat);
        if (new_stat != 0U)
        {
            Bms_RequestFaultLockout("XREADY persistent");
            return 1U;
        }
        if (BQ76920_Init(&register_error) != 0U)
        {
            Bms_RequestFaultLockout("XREADY reinit failed");
            return 1U;
        }
        return 1U;
    }

    if ((sys_stat & (1U << 4)) != 0U)
    {
        Serial_Printf("[FAULT] OVRD_ALERT\r\n");
        Delay_ms(300U);

        if (BQ76920_Init_NoFET_NoCC(&register_error) != 0U)
        {
            Bms_RequestFaultLockout("OVRD_ALERT init failed");
            return 1U;
        }
        (void)BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFFU);
        Delay_ms(300U);
        (void)BQ76920_ReadReg(BQ76920_SYS_STAT, &new_stat);
        if (new_stat != 0U)
        {
            Bms_RequestFaultLockout("OVRD_ALERT persistent");
            return 1U;
        }
        if (BQ76920_Init(&register_error) != 0U)
        {
            Bms_RequestFaultLockout("OVRD_ALERT reinit failed");
            return 1U;
        }
        return 1U;
    }

    if ((sys_stat & (1U << 3)) != 0U)
    {
        UV_Flag = 1U;
    }
    if ((sys_stat & (1U << 2)) != 0U)
    {
        OV_Flag = 1U;
    }

    if ((sys_stat & ((1U << 1) | (1U << 0))) != 0U)
    {
        if ((sys_stat & (1U << 1)) != 0U)
        {
            fault_cnt_scd++;
            Serial_Printf("[FAULT] SCD\r\n");
        }
        if ((sys_stat & (1U << 0)) != 0U)
        {
            fault_cnt_ocd++;
            Serial_Printf("[FAULT] OCD\r\n");
        }

        if (s_scd_ocd_recovered == 0U)
        {
            s_scd_ocd_recovered = 1U;
            Delay_ms(500U);
            if (BQ76920_Init(&register_error) != 0U)
            {
                Bms_RequestFaultLockout("SCD/OCD reinit failed");
                return 1U;
            }
            (void)BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFFU);
        }
        else
        {
            Bms_RequestFaultLockout("SCD/OCD repeated");
        }
        return 1U;
    }

    return 0U;
}

static uint8_t ReadCellMeasurements(void)
{
    uint8_t register_error = 0U;
    uint16_t v1 = 0U;
    uint16_t v2 = 0U;
    uint16_t v3 = 0U;
    uint16_t v4 = 0U;
    uint16_t v5 = 0U;

    if (VCC_BT_ALL_MV(&v1, &v2, &v3, &v4, &v5,
                      &register_error) == 0U)
    {
        taskENTER_CRITICAL();
        g_cache_v1 = v1;
        g_cache_v2 = v2;
        g_cache_v3 = v3;
        g_cache_v4 = v4;
        g_cache_v5 = v5;
        s_valid_bits |= BMS_VALID_CELLS;
        s_cell_last_valid_tick = xTaskGetTickCount();
        taskEXIT_CRITICAL();
        s_cell_consecutive_failures = 0U;
        NoteBqCommunicationResult(1U);
        return 1U;
    }
    else
    {
        if (s_cell_consecutive_failures < 0xFFU)
        {
            s_cell_consecutive_failures++;
        }
        NoteBqCommunicationResult(0U);
        if (s_cell_consecutive_failures >= BQ_FAILURE_LIMIT)
        {
            Bms_RequestFaultLockout("cell measurement failed");
        }
    }
    return 0U;
}

static void ReadTemperature(void)
{
    uint8_t register_error = 0U;
    float temperature = 0.0f;

    if (TemperaTure_TS1(&temperature, &register_error) == 0U)
    {
        taskENTER_CRITICAL();
        g_cache_temp = temperature;
        s_valid_bits |= BMS_VALID_TEMPERATURE;
        s_temp_last_valid_tick = xTaskGetTickCount();
        taskEXIT_CRITICAL();
        s_temp_consecutive_failures = 0U;
        NoteBqCommunicationResult(1U);
    }
    else
    {
        if (s_temp_consecutive_failures < 0xFFU)
        {
            s_temp_consecutive_failures++;
        }
        NoteBqCommunicationResult(0U);
        if (s_temp_consecutive_failures >= BQ_FAILURE_LIMIT)
        {
            Bms_RequestFaultLockout("temperature measurement failed");
        }
    }
}

static void RunProtectionAndBalancing(uint8_t cell_sample_updated)
{
    uint8_t balance_enable;
    uint8_t sys_ctrl2 = 0U;

    if ((s_valid_bits & BMS_VALID_CELLS) != 0U)
    {
        (void)OV_State_Function(&OV_Flag);
        (void)UV_State_Function(&UV_Flag);
        (void)OV_State_Check_Function(&OV_Flag);
        (void)UV_State_Check_Function(&UV_Flag);
    }

    if ((s_valid_bits & BMS_VALID_TEMPERATURE) != 0U)
    {
        (void)OT_State_Function(&OT_Flag);
        (void)UT_State_Function(&UT_Flag);
        (void)OT_State_Check_Function(&OT_Flag);
        (void)UT_State_Check_Function(&UT_Flag);
    }

    if ((s_valid_bits & BMS_VALID_CURRENT) != 0U)
    {
        (void)CHG_State_Function(&CHG_Flag, &g_current);
        (void)CHG_State_Clear_Function(&CHG_Flag, &g_current);
    }

    ApplyMosState();

    balance_enable = ((s_valid_bits &
                       (BMS_VALID_CELLS | BMS_VALID_CURRENT)) ==
                      (BMS_VALID_CELLS | BMS_VALID_CURRENT)) &&
                     (CHG_Flag != 0U) &&
                     (OV_Flag == 0U) && (UV_Flag == 0U) &&
                     (OT_Flag == 0U) && (UT_Flag == 0U);
    if ((s_bms_mode != BMS_MODE_AUTO) || (balance_enable == 0U))
    {
        (void)VD_Open_Function(0U);
    }
    else if (cell_sample_updated != 0U)
    {
        /* Balance timing advances only when a fresh 250-ms cell sample exists. */
        (void)VD_Open_Function(1U);
    }

    if (BQ76920_ReadReg(BQ76920_SYS_CTRL2, &sys_ctrl2) != 0U)
    {
        taskENTER_CRITICAL();
        s_sys_ctrl2_cache = sys_ctrl2;
        taskEXIT_CRITICAL();
    }
}

static void ApplyMosState(void)
{
    uint8_t register_error = 0U;
    uint8_t charge_enabled;
    uint8_t discharge_enabled;
    uint8_t status;

    if (s_bms_mode == BMS_MODE_FAULT_LOCKOUT)
    {
        charge_enabled = 0U;
        discharge_enabled = 0U;
    }
    else if ((s_valid_bits &
              (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE)) !=
             (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE))
    {
        /* Never energise the pack before both safety sensors are valid. */
        charge_enabled = 0U;
        discharge_enabled = 0U;
    }
    else if ((OT_Flag != 0U) || (UT_Flag != 0U) ||
             ((OV_Flag != 0U) && (UV_Flag != 0U)))
    {
        charge_enabled = 0U;
        discharge_enabled = 0U;
    }
    else if (OV_Flag != 0U)
    {
        if (s_bms_mode == BMS_MODE_MANUAL)
        {
            status = CHG_OFF(&register_error);
            if (status != 0U)
            {
                Bms_RequestFaultLockout("manual OV shutdown failed");
            }
            return;
        }
        charge_enabled = 0U;
        discharge_enabled = 1U;
    }
    else if (UV_Flag != 0U)
    {
        if (s_bms_mode == BMS_MODE_MANUAL)
        {
            status = DSG_OFF(&register_error);
            if (status != 0U)
            {
                Bms_RequestFaultLockout("manual UV shutdown failed");
            }
            return;
        }
        charge_enabled = 1U;
        discharge_enabled = 0U;
    }
    else if (s_bms_mode == BMS_MODE_MANUAL)
    {
        return;
    }
    else
    {
        charge_enabled = 1U;
        discharge_enabled = 1U;
    }

    /* Apply both bits in one read-modify-write; no unsafe intermediate state. */
    if (BQ76920_SetFetState(charge_enabled,
                            discharge_enabled,
                            &register_error) != 0U)
    {
        Bms_RequestFaultLockout("MOS state update failed");
    }
}

static void RefreshDataValidity(TickType_t now)
{
    uint32_t expired_bits = 0U;

    taskENTER_CRITICAL();
    if (((s_valid_bits & BMS_VALID_CELLS) != 0U) &&
        ((now - s_cell_last_valid_tick) > pdMS_TO_TICKS(CELL_STALE_LIMIT_MS)))
    {
        s_valid_bits &= ~BMS_VALID_CELLS;
        expired_bits |= BMS_VALID_CELLS;
    }
    if (((s_valid_bits & BMS_VALID_TEMPERATURE) != 0U) &&
        ((now - s_temp_last_valid_tick) > pdMS_TO_TICKS(TEMP_STALE_LIMIT_MS)))
    {
        s_valid_bits &= ~BMS_VALID_TEMPERATURE;
        expired_bits |= BMS_VALID_TEMPERATURE;
    }
    if (((s_valid_bits & BMS_VALID_CURRENT) != 0U) &&
        ((now - s_current_last_valid_tick) >
         pdMS_TO_TICKS(CURRENT_STALE_LIMIT_MS)))
    {
        s_valid_bits &= ~BMS_VALID_CURRENT;
    }
    taskEXIT_CRITICAL();

    if ((expired_bits & BMS_VALID_CELLS) != 0U)
    {
        Bms_RequestFaultLockout("cell data stale");
    }
    if ((expired_bits & BMS_VALID_TEMPERATURE) != 0U)
    {
        Bms_RequestFaultLockout("temperature data stale");
    }
}

static void NoteBqCommunicationResult(uint8_t success)
{
    if (success != 0U)
    {
        s_bq_consecutive_failures = 0U;
        return;
    }

    if (s_bq_consecutive_failures < 0xFFU)
    {
        s_bq_consecutive_failures++;
    }
    s_bq_failure_count++;

    if (s_bq_consecutive_failures >= BQ_FAILURE_LIMIT)
    {
        Bms_RequestFaultLockout("BQ communication failed");
    }
}

void Bms_RequestFaultLockout(const char *reason)
{
    if (s_bms_mode == BMS_MODE_FAULT_LOCKOUT)
    {
        return;
    }

    s_bms_mode = BMS_MODE_FAULT_LOCKOUT;
    s_lockout_reason = reason;
    (void)Disable_FETs();
    LED6_ON();
    Serial_Printf("[LOCKOUT] %s\r\n", reason);
    Bluetooth_Printf("[LOCKOUT] %s\r\n", reason);
}

static void ProcessControlQueue(void)
{
    BmsControlCommand command;

    while (xQueueReceive(s_control_queue, &command, 0U) == pdPASS)
    {
        uint8_t register_error = 0U;
        uint8_t command_status = 0U;

        if ((s_bms_mode == BMS_MODE_FAULT_LOCKOUT) &&
            (command != BMS_COMMAND_RESET_AUTO))
        {
            Serial_Printf("Manual command rejected: fault lockout\r\n");
            Bluetooth_Printf("Manual command rejected: fault lockout\r\n");
            continue;
        }

        switch (command)
        {
            case BMS_COMMAND_DSG_ON:
                if ((UV_Flag != 0U) || (OT_Flag != 0U) ||
                    (UT_Flag != 0U) ||
                    ((s_valid_bits &
                      (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE)) !=
                     (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE)))
                {
                    Serial_Printf("DSG ON rejected: protection/data invalid\r\n");
                    Bluetooth_Printf("DSG ON rejected: protection/data invalid\r\n");
                    break;
                }
                command_status = DSG_ON(&register_error);
                if (command_status == 0U)
                {
                    s_bms_mode = BMS_MODE_MANUAL;
                    Serial_Printf("DSG ON (MANUAL)\r\n");
                    Bluetooth_Printf("DSG ON (MANUAL)\r\n");
                }
                break;

            case BMS_COMMAND_DSG_OFF:
                command_status = DSG_OFF(&register_error);
                if (command_status == 0U)
                {
                    s_bms_mode = BMS_MODE_MANUAL;
                    Serial_Printf("DSG OFF (MANUAL)\r\n");
                    Bluetooth_Printf("DSG OFF (MANUAL)\r\n");
                }
                break;

            case BMS_COMMAND_CHG_ON:
                if ((OV_Flag != 0U) || (OT_Flag != 0U) ||
                    (UT_Flag != 0U) ||
                    ((s_valid_bits &
                      (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE)) !=
                     (BMS_VALID_CELLS | BMS_VALID_TEMPERATURE)))
                {
                    Serial_Printf("CHG ON rejected: protection/data invalid\r\n");
                    Bluetooth_Printf("CHG ON rejected: protection/data invalid\r\n");
                    break;
                }
                command_status = CHG_ON(&register_error);
                if (command_status == 0U)
                {
                    s_bms_mode = BMS_MODE_MANUAL;
                    Serial_Printf("CHG ON (MANUAL)\r\n");
                    Bluetooth_Printf("CHG ON (MANUAL)\r\n");
                }
                break;

            case BMS_COMMAND_CHG_OFF:
                command_status = CHG_OFF(&register_error);
                if (command_status == 0U)
                {
                    s_bms_mode = BMS_MODE_MANUAL;
                    Serial_Printf("CHG OFF (MANUAL)\r\n");
                    Bluetooth_Printf("CHG OFF (MANUAL)\r\n");
                }
                break;

            case BMS_COMMAND_RESET_AUTO:
                if (s_bms_mode == BMS_MODE_FAULT_LOCKOUT)
                {
                    Serial_Printf("AUTO reset rejected: fault lockout\r\n");
                    Bluetooth_Printf("AUTO reset rejected: fault lockout\r\n");
                    break;
                }
                s_bms_mode = BMS_MODE_AUTO;
                Serial_Printf("AUTO mode; protection latches retained\r\n");
                Bluetooth_Printf("AUTO mode; protection latches retained\r\n");
                break;

            default:
                configASSERT(0);
                break;
        }

        if (command_status != 0U)
        {
            Serial_Printf("Manual command error: 0x%02X\r\n",
                          register_error);
        }
    }
}

static void ProcessRxByte(uint8_t byte, char *buffer, uint8_t *index)
{
    if ((byte == '\r') || (byte == '\n'))
    {
        if (*index > 0U)
        {
            buffer[*index] = '\0';
            ProcessCommand(buffer);
            *index = 0U;
        }
        return;
    }

    if (*index < (COMMAND_BUFFER_SIZE - 1U))
    {
        buffer[*index] = (char)byte;
        (*index)++;
    }
    else
    {
        *index = 0U;
        Serial_Printf("Command too long\r\n");
    }
}

static void ProcessCommand(char *command)
{
    char *token = strtok(command, " ");
    BmsControlCommand control_command;
    uint8_t is_control_command = 1U;

    if (token == NULL)
    {
        return;
    }

    if (strcmp(token, "1") == 0)
    {
        PrintAllStatus();
        is_control_command = 0U;
    }
    else if (strcmp(token, "2") == 0)
    {
        control_command = BMS_COMMAND_DSG_ON;
    }
    else if (strcmp(token, "3") == 0)
    {
        control_command = BMS_COMMAND_DSG_OFF;
    }
    else if (strcmp(token, "4") == 0)
    {
        control_command = BMS_COMMAND_CHG_ON;
    }
    else if (strcmp(token, "5") == 0)
    {
        control_command = BMS_COMMAND_CHG_OFF;
    }
    else if (strcmp(token, "6") == 0)
    {
        control_command = BMS_COMMAND_RESET_AUTO;
    }
    else if (strcmp(token, "7") == 0)
    {
        if (s_ai_valid != 0U)
        {
            Serial_Printf("AI_SOC: %.2f%%\r\n", s_ai_soc * 100.0f);
            Bluetooth_Printf("AI_SOC: %.2f%%\r\n", s_ai_soc * 100.0f);
        }
        else
        {
            Serial_Printf("AI not ready\r\n");
            Bluetooth_Printf("AI not ready\r\n");
        }
        is_control_command = 0U;
    }
    else
    {
        Serial_Printf("Unknown command: %s\r\n", token);
        Bluetooth_Printf("Unknown command: %s\r\n", token);
        is_control_command = 0U;
    }

    if ((is_control_command != 0U) &&
        (xQueueSend(s_control_queue, &control_command, 0U) != pdPASS))
    {
        Serial_Printf("Control queue full\r\n");
    }
}

static void CopyStatusSnapshot(BmsStatusSnapshot *snapshot)
{
    configASSERT(snapshot != NULL);

    taskENTER_CRITICAL();
    snapshot->cell_mv[0] = g_cache_v1;
    snapshot->cell_mv[1] = g_cache_v2;
    snapshot->cell_mv[2] = g_cache_v3;
    snapshot->cell_mv[3] = g_cache_v4;
    snapshot->cell_mv[4] = g_cache_v5;
    snapshot->temperature_c = g_cache_temp;
    snapshot->current_a = g_current;
    snapshot->charge_ah = charge_Ah;
    snapshot->discharge_ah = discharge_Ah;
    snapshot->soc_percent = soc;
    snapshot->ai_soc = s_ai_soc;
    snapshot->valid_bits = s_valid_bits;
    snapshot->cc_sequence = s_cc_sequence;
    snapshot->sys_ctrl2 = s_sys_ctrl2_cache;
    snapshot->balance_cell = g_balance_cell;
    snapshot->balance_time_s = g_balance_time;
    snapshot->manual_mode = (uint8_t)s_bms_mode;
    snapshot->ai_valid = s_ai_valid;
    taskEXIT_CRITICAL();
}

static void CheckTaskStack(TaskHandle_t task, const char *name,
                           uint32_t warning_bit)
{
    UBaseType_t watermark = uxTaskGetStackHighWaterMark(task);

    if ((watermark < STACK_WARNING_WORDS) &&
        ((s_stack_warning_mask & warning_bit) == 0U))
    {
        s_stack_warning_mask |= warning_bit;
        Serial_Printf("[HEALTH] low stack: %s=%lu words\r\n",
                      name, (unsigned long)watermark);
    }
}

static void PrintAllStatus(void)
{
    BmsStatusSnapshot snapshot;
    const char *mode;

    CopyStatusSnapshot(&snapshot);
    if (snapshot.manual_mode == (uint8_t)BMS_MODE_FAULT_LOCKOUT)
    {
        mode = "LOCKOUT";
    }
    else if (snapshot.manual_mode == (uint8_t)BMS_MODE_MANUAL)
    {
        mode = "MANUAL";
    }
    else
    {
        mode = "AUTO";
    }

    Serial_Printf("V: %u, %u, %u, %u, %u mV T: %.1f C valid=0x%02lX\r\n",
                  snapshot.cell_mv[0], snapshot.cell_mv[1],
                  snapshot.cell_mv[2], snapshot.cell_mv[3],
                  snapshot.cell_mv[4], snapshot.temperature_c,
                  (unsigned long)snapshot.valid_bits);
    Bluetooth_Printf("V: %u, %u, %u, %u, %u mV T: %.1f C\r\n",
                     snapshot.cell_mv[0], snapshot.cell_mv[1],
                     snapshot.cell_mv[2], snapshot.cell_mv[3],
                     snapshot.cell_mv[4], snapshot.temperature_c);

    if (snapshot.balance_cell <= 4U)
    {
        Serial_Printf("MOS: CHG=%s DSG=%s mode=%s BAL=C%u %.1fs I=%.3fA\r\n",
                      ((snapshot.sys_ctrl2 & 1U) != 0U) ? "ON" : "OFF",
                      ((snapshot.sys_ctrl2 & 2U) != 0U) ? "ON" : "OFF",
                      mode, snapshot.balance_cell + 1U,
                      snapshot.balance_time_s, snapshot.current_a);
        Bluetooth_Printf("MOS: CHG=%s DSG=%s mode=%s BAL=C%u I=%.3fA\r\n",
                         ((snapshot.sys_ctrl2 & 1U) != 0U) ? "ON" : "OFF",
                         ((snapshot.sys_ctrl2 & 2U) != 0U) ? "ON" : "OFF",
                         mode, snapshot.balance_cell + 1U,
                         snapshot.current_a);
    }
    else
    {
        Serial_Printf("MOS: CHG=%s DSG=%s mode=%s BAL=OFF I=%.3fA\r\n",
                      ((snapshot.sys_ctrl2 & 1U) != 0U) ? "ON" : "OFF",
                      ((snapshot.sys_ctrl2 & 2U) != 0U) ? "ON" : "OFF",
                      mode, snapshot.current_a);
        Bluetooth_Printf("MOS: CHG=%s DSG=%s mode=%s BAL=OFF I=%.3fA\r\n",
                         ((snapshot.sys_ctrl2 & 1U) != 0U) ? "ON" : "OFF",
                         ((snapshot.sys_ctrl2 & 2U) != 0U) ? "ON" : "OFF",
                         mode, snapshot.current_a);
    }

    if (s_bms_mode == BMS_MODE_FAULT_LOCKOUT)
    {
        Serial_Printf("LOCKOUT: %s, BQ_FAIL=%lu\r\n", s_lockout_reason,
                      (unsigned long)s_bq_failure_count);
        Bluetooth_Printf("LOCKOUT: %s\r\n", s_lockout_reason);
    }

    Serial_Printf("Ah: chg=%.4f dis=%.4f SOC=%.1f%% CC=%lu drop=%lu\r\n",
                  snapshot.charge_ah, snapshot.discharge_ah,
                  snapshot.soc_percent,
                  (unsigned long)snapshot.cc_sequence,
                  (unsigned long)s_cc_queue_drop_count);
    Bluetooth_Printf("Ah: chg=%.4f dis=%.4f SOC=%.1f%%\r\n",
                     snapshot.charge_ah, snapshot.discharge_ah,
                     snapshot.soc_percent);

    if (snapshot.ai_valid != 0U)
    {
        Serial_Printf("AI_SOC: %.2f%%\r\n", snapshot.ai_soc * 100.0f);
        Bluetooth_Printf("AI_SOC: %.2f%%\r\n", snapshot.ai_soc * 100.0f);
    }
}

static float OcvToSoc(float cell_mv)
{
    static const float voltage_mv[] =
    {
        3000.0f, 3460.0f, 3550.0f, 3600.0f, 3630.0f, 3660.0f,
        3740.0f, 3820.0f, 3920.0f, 4030.0f, 4180.0f
    };
    static const float soc_percent[] =
    {
        0.0f, 10.0f, 20.0f, 30.0f, 40.0f, 50.0f,
        60.0f, 70.0f, 80.0f, 90.0f, 100.0f
    };
    uint32_t i;

    if (cell_mv <= voltage_mv[0])
    {
        return 0.0f;
    }
    if (cell_mv >= voltage_mv[10])
    {
        return 100.0f;
    }

    for (i = 0U; i < 10U; i++)
    {
        if ((cell_mv >= voltage_mv[i]) &&
            (cell_mv <= voltage_mv[i + 1U]))
        {
            float ratio = (cell_mv - voltage_mv[i]) /
                          (voltage_mv[i + 1U] - voltage_mv[i]);
            return soc_percent[i] +
                   ratio * (soc_percent[i + 1U] - soc_percent[i]);
        }
    }

    return 50.0f;
}

static uint8_t AiInit(void)
{
    stai_return_code result;
    stai_ptr activations[] = {s_ai_activations};

    result = stai_network_init(s_network_context);
    if (result != STAI_SUCCESS)
    {
        Serial_Printf("AI init error=%d\r\n", result);
        return 0U;
    }

    result = stai_network_set_activations(s_network_context,
                                          activations, 1U);
    if (result != STAI_SUCCESS)
    {
        Serial_Printf("AI activation error=%d\r\n", result);
        return 0U;
    }

    Serial_Printf("AI ready (ResNet-GRU-Attention v4.0)\r\n");
    return 1U;
}

static void AiFeedAndInfer(float voltage_mv, float current_a,
                           float temperature_c)
{
    static float ordered_input[50][3];
    float voltage_v = voltage_mv / 1000.0f;
    float *input;
    uint8_t position;
    uint8_t i;
    stai_return_code result;

    s_ai_input_buffer[s_ai_buffer_index][0] =
        (voltage_v - 2.496f) / 1.709f;
    s_ai_input_buffer[s_ai_buffer_index][1] =
        (current_a + 4.00030f) / 6.01528f;
    s_ai_input_buffer[s_ai_buffer_index][2] = temperature_c / 45.0f;

    s_ai_buffer_index++;
    if (s_ai_buffer_index >= 50U)
    {
        s_ai_buffer_index = 0U;
        s_ai_buffer_full = 1U;
    }
    if (s_ai_buffer_full == 0U)
    {
        return;
    }

    position = s_ai_buffer_index;
    for (i = 0U; i < 50U; i++)
    {
        uint8_t channel;

        for (channel = 0U; channel < 3U; channel++)
        {
            float value = s_ai_input_buffer[position][channel];

            if (value < 0.0f)
            {
                value = 0.0f;
            }
            else if (value > 1.0f)
            {
                value = 1.0f;
            }
            ordered_input[i][channel] = value;
        }
        position = (uint8_t)((position + 1U) % 50U);
    }

    memset(s_ai_activations, 0, STAI_NETWORK_ACTIVATIONS_SIZE);
    input = (float *)s_ai_activations;
    for (i = 0U; i < 50U; i++)
    {
        input[i * 3U] = ordered_input[i][0];
        input[i * 3U + 1U] = ordered_input[i][1];
        input[i * 3U + 2U] = ordered_input[i][2];
    }

    result = stai_network_run(s_network_context, STAI_MODE_SYNC);
    if (result == STAI_SUCCESS)
    {
        float result_soc = *(float *)s_ai_activations + 0.23f;

        if (result_soc < 0.0f)
        {
            result_soc = 0.0f;
        }
        else if (result_soc > 1.0f)
        {
            result_soc = 1.0f;
        }

        taskENTER_CRITICAL();
        s_ai_soc = result_soc;
        s_ai_valid = 1U;
        taskEXIT_CRITICAL();
    }
    else
    {
        taskENTER_CRITICAL();
        s_ai_valid = 0U;
        taskEXIT_CRITICAL();
    }
}

void vApplicationStackOverflowHook(TaskHandle_t task, char *task_name)
{
    (void)task;
    (void)task_name;
    vBmsAssertCalled(__FILE__, __LINE__);
}

void vBmsAssertCalled(const char *file, int line)
{
    taskDISABLE_INTERRUPTS();
    g_bms_assert_file = file;
    g_bms_assert_line = line;

    for (;;)
    {
        /* Do not feed IWDG: retain file/line for the debugger, then reset. */
    }
}
