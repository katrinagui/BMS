/**
 * @file    MY_hanshu.c
 * @brief   Software protection decisions and passive balancing control.
 *
 * BmsControlTask is the sole owner of this module and the BQ76920 bus. Sensor
 * functions only update software state; ApplyMosState() in main.c is the one
 * place that applies the resulting CHG/DSG decision.
 */

#include "MY_hanshu.h"

#include "BQ76920.h"
#include "BQ76920_Reg.h"
#include "LED.h"
#include "Serial.h"

#include <stddef.h>

#define CELL_COUNT                    5U
#define NO_BALANCE_CELL               0xFFU
#define BALANCE_DELTA_MV              20U
#define BALANCE_MIN_HOLD_SAMPLES      4U
#define CONTROL_PERIOD_SECONDS        0.25f

#define CELL_OV_TRIP_MV               4195U
#define CELL_OV_RECOVERY_MV           4100U
#define CELL_UV_TRIP_MV               2515U
#define CELL_UV_RECOVERY_MV           3000U
#define TEMPERATURE_OT_TRIP_C         60.0f
#define TEMPERATURE_OT_RECOVERY_C     55.0f
#define TEMPERATURE_UT_TRIP_C        (-10.0f)
#define TEMPERATURE_UT_RECOVERY_C    (-5.0f)
#define CHARGE_START_CURRENT_A        0.01f
#define CHARGE_STOP_CURRENT_A         0.0f

extern void Bms_RequestFaultLockout(const char *reason);

extern uint16_t g_cache_v1;
extern uint16_t g_cache_v2;
extern uint16_t g_cache_v3;
extern uint16_t g_cache_v4;
extern uint16_t g_cache_v5;
extern float g_cache_temp;

extern uint16_t fault_cnt_ov;
extern uint16_t fault_cnt_uv;
extern uint16_t fault_cnt_ot;
extern uint16_t fault_cnt_ut;

uint8_t g_balance_cell = NO_BALANCE_CELL;
float g_balance_time = 0.0f;

static void SetBalanceLeds(uint8_t cell_index);
static uint8_t AllCellsAtMost(uint16_t threshold_mv);
static uint8_t AllCellsAtLeast(uint16_t threshold_mv);
static uint8_t ClearHardwareFault(uint8_t fault_bit,
                                  const char *failure_reason);

uint8_t Disable_FETs(void)
{
    uint8_t register_error;

    if (BQ76920_SetFetState(0U, 0U, &register_error) != 0U)
    {
        Serial_Printf("Disable FETs failed: reg=0x%02X\r\n",
                      register_error);
        return 1U;
    }
    return 0U;
}

uint8_t Enable_FETs(void)
{
    uint8_t register_error;

    if (BQ76920_SetFetState(1U, 1U, &register_error) != 0U)
    {
        Serial_Printf("Enable FETs failed: reg=0x%02X\r\n",
                      register_error);
        return 1U;
    }
    return 0U;
}

void Manual_Intervention(const char *reason)
{
    if (Disable_FETs() != 0U)
    {
        Serial_Printf("FATAL: unable to confirm FET shutdown\r\n");
    }
    LED6_ON();
    Serial_Printf("FATAL: %s; manual reset required\r\n",
                  reason != NULL ? reason : "unspecified fault");
    Bms_RequestFaultLockout(reason);
}

uint8_t OV_State_Function(uint8_t *ov_flag)
{
    if (ov_flag == NULL)
    {
        return 1U;
    }
    if ((*ov_flag == 0U) &&
        ((g_cache_v1 > CELL_OV_TRIP_MV) ||
         (g_cache_v2 > CELL_OV_TRIP_MV) ||
         (g_cache_v3 > CELL_OV_TRIP_MV) ||
         (g_cache_v4 > CELL_OV_TRIP_MV) ||
         (g_cache_v5 > CELL_OV_TRIP_MV)))
    {
        *ov_flag = 1U;
        fault_cnt_ov++;
    }
    return 0U;
}

uint8_t UV_State_Function(uint8_t *uv_flag)
{
    if (uv_flag == NULL)
    {
        return 1U;
    }
    if ((*uv_flag == 0U) &&
        ((g_cache_v1 < CELL_UV_TRIP_MV) ||
         (g_cache_v2 < CELL_UV_TRIP_MV) ||
         (g_cache_v3 < CELL_UV_TRIP_MV) ||
         (g_cache_v4 < CELL_UV_TRIP_MV) ||
         (g_cache_v5 < CELL_UV_TRIP_MV)))
    {
        *uv_flag = 1U;
        fault_cnt_uv++;
    }
    return 0U;
}

uint8_t OT_State_Function(uint8_t *ot_flag)
{
    if (ot_flag == NULL)
    {
        return 1U;
    }
    if ((*ot_flag == 0U) && (g_cache_temp > TEMPERATURE_OT_TRIP_C))
    {
        *ot_flag = 1U;
        fault_cnt_ot++;
    }
    return 0U;
}

uint8_t UT_State_Function(uint8_t *ut_flag)
{
    if (ut_flag == NULL)
    {
        return 1U;
    }
    if ((*ut_flag == 0U) && (g_cache_temp < TEMPERATURE_UT_TRIP_C))
    {
        *ut_flag = 1U;
        fault_cnt_ut++;
    }
    return 0U;
}

uint8_t CHG_State_Function(uint8_t *charge_flag, float *current_a)
{
    if ((charge_flag == NULL) || (current_a == NULL))
    {
        return 1U;
    }
    if ((*charge_flag == 0U) && (*current_a > CHARGE_START_CURRENT_A))
    {
        *charge_flag = 1U;
    }
    return 0U;
}

uint8_t CHG_State_Clear_Function(uint8_t *charge_flag, float *current_a)
{
    if ((charge_flag == NULL) || (current_a == NULL))
    {
        return 1U;
    }
    if ((*charge_flag != 0U) && (*current_a <= CHARGE_STOP_CURRENT_A))
    {
        *charge_flag = 0U;
    }
    return 0U;
}

static uint8_t AllCellsAtMost(uint16_t threshold_mv)
{
    return ((g_cache_v1 <= threshold_mv) &&
            (g_cache_v2 <= threshold_mv) &&
            (g_cache_v3 <= threshold_mv) &&
            (g_cache_v4 <= threshold_mv) &&
            (g_cache_v5 <= threshold_mv)) ? 1U : 0U;
}

static uint8_t AllCellsAtLeast(uint16_t threshold_mv)
{
    return ((g_cache_v1 >= threshold_mv) &&
            (g_cache_v2 >= threshold_mv) &&
            (g_cache_v3 >= threshold_mv) &&
            (g_cache_v4 >= threshold_mv) &&
            (g_cache_v5 >= threshold_mv)) ? 1U : 0U;
}

static uint8_t ClearHardwareFault(uint8_t fault_bit,
                                  const char *failure_reason)
{
    uint8_t system_status;

    if ((BQ76920_WriteReg(BQ76920_SYS_STAT, fault_bit) == 0U) ||
        (BQ76920_ReadReg(BQ76920_SYS_STAT, &system_status) == 0U) ||
        ((system_status & fault_bit) != 0U))
    {
        Manual_Intervention(failure_reason);
        return 1U;
    }
    return 0U;
}

uint8_t OV_State_Check_Function(uint8_t *ov_flag)
{
    if (ov_flag == NULL)
    {
        return 1U;
    }
    if ((*ov_flag != 0U) && AllCellsAtMost(CELL_OV_RECOVERY_MV))
    {
        /* Clear the software latch only after hardware acknowledges W1C. */
        if (ClearHardwareFault(BQ76920_STAT_OV,
                               "unable to clear OV fault") != 0U)
        {
            return 1U;
        }
        *ov_flag = 0U;
    }
    return 0U;
}

uint8_t UV_State_Check_Function(uint8_t *uv_flag)
{
    if (uv_flag == NULL)
    {
        return 1U;
    }
    if ((*uv_flag != 0U) && AllCellsAtLeast(CELL_UV_RECOVERY_MV))
    {
        if (ClearHardwareFault(BQ76920_STAT_UV,
                               "unable to clear UV fault") != 0U)
        {
            return 1U;
        }
        *uv_flag = 0U;
    }
    return 0U;
}

uint8_t OT_State_Check_Function(uint8_t *ot_flag)
{
    if (ot_flag == NULL)
    {
        return 1U;
    }
    if ((*ot_flag != 0U) &&
        (g_cache_temp <= TEMPERATURE_OT_RECOVERY_C))
    {
        *ot_flag = 0U;
    }
    return 0U;
}

uint8_t UT_State_Check_Function(uint8_t *ut_flag)
{
    if (ut_flag == NULL)
    {
        return 1U;
    }
    if ((*ut_flag != 0U) &&
        (g_cache_temp >= TEMPERATURE_UT_RECOVERY_C))
    {
        *ut_flag = 0U;
    }
    return 0U;
}

static void SetBalanceLeds(uint8_t cell_index)
{
    LED1_OFF();
    LED2_OFF();
    LED3_OFF();
    LED4_OFF();
    LED5_OFF();

    switch (cell_index)
    {
        case 0U: LED1_ON(); break;
        case 1U: LED2_ON(); break;
        case 2U: LED3_ON(); break;
        case 3U: LED4_ON(); break;
        case 4U: LED5_ON(); break;
        default: break;
    }
}

uint8_t VD_Open_Function(uint8_t enable)
{
    static uint8_t target_cell = NO_BALANCE_CELL;
    static uint8_t applied_mask = 0xFFU;
    static uint32_t target_age_samples = 0U;
    uint16_t cell_voltage[CELL_COUNT];
    uint16_t second_highest = 0U;
    uint8_t highest_cell = 0U;
    uint8_t desired_cell = NO_BALANCE_CELL;
    uint8_t desired_mask;
    uint8_t register_error;
    uint8_t cell;

    cell_voltage[0] = g_cache_v1;
    cell_voltage[1] = g_cache_v2;
    cell_voltage[2] = g_cache_v3;
    cell_voltage[3] = g_cache_v4;
    cell_voltage[4] = g_cache_v5;

    if (enable != 0U)
    {
        for (cell = 1U; cell < CELL_COUNT; cell++)
        {
            if (cell_voltage[cell] > cell_voltage[highest_cell])
            {
                highest_cell = cell;
            }
        }
        for (cell = 0U; cell < CELL_COUNT; cell++)
        {
            if ((cell != highest_cell) &&
                (cell_voltage[cell] > second_highest))
            {
                second_highest = cell_voltage[cell];
            }
        }
        if ((uint32_t)cell_voltage[highest_cell] >
            ((uint32_t)second_highest + BALANCE_DELTA_MV))
        {
            desired_cell = highest_cell;
        }
    }

    if (desired_cell == NO_BALANCE_CELL)
    {
        target_cell = NO_BALANCE_CELL;
        target_age_samples = 0U;
    }
    else if (target_cell == NO_BALANCE_CELL)
    {
        target_cell = desired_cell;
        target_age_samples = 0U;
    }
    else if ((desired_cell != target_cell) &&
             (target_age_samples >= BALANCE_MIN_HOLD_SAMPLES))
    {
        target_cell = desired_cell;
        target_age_samples = 0U;
    }

    if (target_cell != NO_BALANCE_CELL)
    {
        if (target_age_samples < UINT32_MAX)
        {
            target_age_samples++;
        }
        desired_mask = (uint8_t)(1U << target_cell);
    }
    else
    {
        desired_mask = 0U;
    }

    /* One verified whole-register update avoids transient multi-cell states. */
    if (desired_mask != applied_mask)
    {
        if (BQ76920_SetBalanceMask(desired_mask, &register_error) != 0U)
        {
            (void)BQ76920_SetBalanceMask(0U, &register_error);
            applied_mask = 0xFFU;
            target_cell = NO_BALANCE_CELL;
            target_age_samples = 0U;
            g_balance_cell = NO_BALANCE_CELL;
            g_balance_time = 0.0f;
            SetBalanceLeds(NO_BALANCE_CELL);
            Manual_Intervention("unable to update balance mask");
            return 1U;
        }
        applied_mask = desired_mask;
        SetBalanceLeds(target_cell);
    }

    g_balance_cell = target_cell;
    g_balance_time = target_cell != NO_BALANCE_CELL ?
                     ((float)target_age_samples * CONTROL_PERIOD_SECONDS) :
                     0.0f;
    return 0U;
}
