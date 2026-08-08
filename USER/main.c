/********************************************
 * @file    main.c
 * @brief   BMS Main Program (STM32F407 + BQ76920)
 *
 * @details Ported from STM32F103 BMS demo, adapted for F407 platform
 *          - AFE: BQ76920 via I2C (PB6/SCL, PB7/SDA)
 *          - Serial: USART1 (PA9/TX, PA10/RX) @ 115200bps
 *          - LED: 6ch PB10~PB15 (active-low)
 *
 * Main loop (10ms):
 *   1. Poll_SYS_STAT()    - Hardware fault polling
 *   2. OV/UV/OT/UT check  - Software threshold detection (MY_hanshu)
 *   3. CHG state detect   - Charge/discharge detection
 *   4. Periodic print     - Every 100 loops (~1 second)
 *   5. Fault recovery     - Check if faults have cleared
 *   6. Flag_State_Function- Restore MOSFETs based on flag combination
 *   7. VD_Open_Function   - Cell balancing during charge
 *   8. Ah integration     - TIM6 100ms precise coulomb counting
 *   9. Serial command     - USART1 (PA9/PA10)
 *  10. BT command          - USART2 (PA2/PA3)
 *
 * Commands: 1=Status  2=DSG ON  3=DSG OFF  4=CHG ON  5=CHG OFF  6=RESET
 *   1  - Print all status
 *   2  - Force discharge MOS on
 *   3  - Force discharge MOS off
 *   4  - Force charge MOS on
 *   5  - Force charge MOS off
 *   6  - Clear all software flags
 ********************************************/

#include "stm32f4xx.h"
#include "stm32f4xx_iwdg.h"
#include "Delay.h"
#include "sys.h"
#include "MyI2C.h"
#include "BQ76920.h"
#include "BQ76920_Reg.h"
#include "Serial.h"
#include "Bluetooth.h"
#include "MY_hanshu.h"
#include "LED.h"
#include <stdlib.h>
#include <string.h>
#include <stdio.h>
#include <math.h>
#include "network.h"

/* Debug macro: define DEBUG_BMS to enable debug prints */
#ifdef DEBUG_BMS
  #define BMS_DBG(fmt, ...)  Serial_Printf("[BMS] " fmt "\r\n", ##__VA_ARGS__)
#else
  #define BMS_DBG(fmt, ...)
#endif


/* Constants */
#define TASK_PERIOD_MS    10      /* Main loop period (ms)                   */
#define PRINT_INTERVAL    100     /* Print interval (loop counts)            */
#define CMD_BUF_SIZE      64      /* Command buffer size                     */

/* Global variables */

/* Fault flags (set by hardware/software, cleared on recovery) */
uint8_t OV_Flag  = 0;             /* Over-voltage                           */
uint8_t UV_Flag  = 0;             /* Under-voltage                          */
uint8_t OT_Flag  = 0;             /* Over-temperature (discharge)            */
uint8_t UT_Flag  = 0;             /* Under-temperature (charge)              */
uint8_t CHG_Flag = 0;             /* Charge state (1=charging)               */
uint8_t ODC_Flag = 0;             /* Over-current discharge (reserved)       */
uint8_t OCC_Flag = 0;             /* Over-current charge (reserved)          */

float   g_current = 0.0f;         /* Instantaneous coulomb counter (A)       */

/* Fault counters (persistent across resets via debug print) */
uint16_t fault_cnt_ov  = 0;
uint16_t fault_cnt_uv  = 0;
uint16_t fault_cnt_ot  = 0;
uint16_t fault_cnt_ut  = 0;
uint16_t fault_cnt_scd = 0;
uint16_t fault_cnt_ocd = 0;
uint16_t fault_cnt_xready = 0;
float   charge_Ah    = 0.0f;      /* Accumulated charge (Ah)                */
float   discharge_Ah = 0.0f;      /* Accumulated discharge (Ah)             */
#define BAT_CAPACITY_Ah 2.0f   /* Battery rated capacity (Ah), from SP20-1 0.05C OCV test (avg 2.04Ah) */
#define RSENSE_MOHM    5.0f   /* Sense resistor (mOhm), adjust to match hardware! */
#define CC_TRIM         0.9900f   /* Current calibration: measured_A * CC_TRIM = actual_A
                                   e.g. if displayed 1.14A but actual is 1.00A, set to 0.877 */
float   soc = 100.0f;              /* State of Charge (%), fallback value     */
static uint8_t soc_from_ocv = 0;  /* 0=need OCV estimate, 1=done               */
static float   soc_initial  = 100.0f;/* SOC baseline from OCV (or fallback 100%)    */

float   g_net_Ah = 0.0f;                /* Net Ah accumulator                  */
volatile uint8_t g_integrate_flag = 0;  /* TIM6 100ms integration flag         */

static uint8_t scd_ocd_recovered = 0;  /* SCD/OCD recovery flag               */

/* Sensor cache (read once per main loop, shared by all consumers) */
uint16_t g_cache_v1 = 0, g_cache_v2 = 0, g_cache_v3 = 0, g_cache_v4 = 0, g_cache_v5 = 0;
float    g_cache_temp = 0.0f;

/* Serial command buffer */
char    cmd_buffer[CMD_BUF_SIZE];
uint8_t cmd_index = 0;

/* Bluetooth command buffer */
char    bt_cmd_buffer[CMD_BUF_SIZE];
uint8_t bt_cmd_index = 0;

/* Function declarations */

/* ---- AI SOC Estimation (ST Edge AI Core v4.0) ---- */
#define AI_INFER_INTERVAL  1000
STAI_NETWORK_CONTEXT_DECLARE(network_ctx, STAI_NETWORK_CONTEXT_SIZE);
static STAI_ALIGNED(8) uint8_t ai_activations[STAI_NETWORK_ACTIVATIONS_SIZE];
static float ai_input_buf[50][3];
static uint8_t  ai_buf_idx   = 0;
static uint8_t  ai_buf_full  = 0;
static float    ai_soc       = 0.0f;
static uint8_t  ai_ok        = 0;
void AI_Init(void);
void AI_FeedAndInfer(float v_mv, float i_a, float t_c);

static uint8_t Poll_SYS_STAT(void);
void ProcessCommand(char *cmd);
void PrintAllStatus(void);
void IntegrateCurrent(void);

/**
  * @brief  Poll BQ76920 hardware fault register SYS_STAT
  *
  * SYS_STAT bit order:
  *   bit7: CC_READY      -> Read coulomb counter, update g_current
  *   bit5: DEVICE_XREADY -> Full recovery (re-init -> clear flags -> re-init)
  *   bit4: OVRD_ALERT    -> Same as XREADY recovery procedure
  *   bit3: UV            -> Set UV_Flag
  *   bit2: OV            -> Set OV_Flag
  *   bit1: SCD           -> 1st time auto-recover, 2nd time manual intervention
  *   bit0: OCD           -> Same as SCD
  *
  * @retval 0=normal, 1=fault event occurred
  */
static uint8_t Poll_SYS_STAT(void)
{
    uint8_t reg_error = 0;
    uint8_t sys_stat  = 0;
    uint8_t status;
    uint8_t new_stat;

    /* Read SYS_STAT register */
    if (BQ76920_ReadReg(BQ76920_SYS_STAT, &sys_stat) == 0)
        return 0;

    if (sys_stat == 0)
        return 0;                   /* No fault bits */

    /* -------- bit7: CC_READY -------- */
    if (sys_stat & (1 << 7)) {
        float current = 0.0f;
        status = CC_A(&current, &reg_error);
        if (status == 0)
            g_current = current * CC_TRIM;
        else
            Serial_Printf("CC_A error: 0x%02X\r\n", reg_error);
        sys_stat &= ~(1 << 7);
    }

    if (sys_stat == 0)
        return 0;

    /* -------- bit5: DEVICE_XREADY -------- */
    if (sys_stat & (1 << 5)) {
        fault_cnt_xready++;
            Serial_Printf("[FAULT] DEVICE_XREADY\r\n");
        Delay_ms(300);

        /* Step 1: Soft reset (disable ADC, FET, CC) */
        if (BQ76920_Init_NoFET_NoCC(&reg_error) != 0)
            Manual_Intervention("XREADY init fail");

        /* Step 2: Clear all fault flags */
        BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFF);
        Delay_ms(300);
        BQ76920_ReadReg(BQ76920_SYS_STAT, &new_stat);
        if (new_stat != 0)
            Manual_Intervention("XREADY persistent");

        /* Step 3: Re-init + restore FET */
        if (BQ76920_Init(&reg_error) != 0)
            Manual_Intervention("XREADY reinit fail");
        if (Enable_FETs() != 0)
            Manual_Intervention("XREADY FET fail");

        return 0;
    }

    /* -------- bit4: OVRD_ALERT -------- */
    if (sys_stat & (1 << 4)) {
        Serial_Printf("[FAULT] OVRD_ALERT\r\n");
        Delay_ms(300);

        /* Same as XREADY recovery */
        if (BQ76920_Init_NoFET_NoCC(&reg_error) != 0)
            Manual_Intervention("OVRD_ALERT init fail");
        BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFF);
        Delay_ms(300);
        BQ76920_ReadReg(BQ76920_SYS_STAT, &new_stat);
        if (new_stat != 0)
            Manual_Intervention("OVRD_ALERT persistent");
        if (BQ76920_Init(&reg_error) != 0)
            Manual_Intervention("OVRD_ALERT reinit fail");
        if (Enable_FETs() != 0)
            Manual_Intervention("OVRD_ALERT FET fail");

        return 0;
    }

    /* -------- bit3: UV (chip auto-disables DSG) -------- */
    if (sys_stat & (1 << 3)) {
        UV_Flag = 1;
    }

    /* -------- bit2: OV (chip auto-disables CHG) -------- */
    if (sys_stat & (1 << 2)) {
        OV_Flag = 1;
    }

    /* -------- bit1: SCD / bit0: OCD -------- */
    if ((sys_stat & (1 << 1)) || (sys_stat & (1 << 0))) {
        fault_cnt_scd++;
            if (sys_stat & (1 << 1)) Serial_Printf("[FAULT] SCD\r\n");
        fault_cnt_ocd++;
            if (sys_stat & (1 << 0)) Serial_Printf("[FAULT] OCD\r\n");

        if (scd_ocd_recovered == 0) {
            /* First trigger: auto-recover */
            scd_ocd_recovered = 1;
            Delay_ms(500);
            if (BQ76920_Init(&reg_error) != 0)
                Manual_Intervention("SCD/OCD reinit fail");
            BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFF);
            if (Enable_FETs() != 0)
                Manual_Intervention("SCD/OCD FET fail");
        } else {
            /* Repeated trigger: manual intervention */
            Manual_Intervention("SCD/OCD repeated");
        }
        return 1;
    }

    return 0;
}

/**
  * @brief  Print all system status via serial
  */
void PrintAllStatus(void)
{
    uint8_t  sys_ctrl2 = 0;

    /* Read MOSFET register only (sensor values cached by main loop) */
    BQ76920_ReadReg(BQ76920_SYS_CTRL2, &sys_ctrl2);

    /* Cell voltage + temperature */
    Serial_Printf("V: %d, %d, %d, %d, %d mV  T: %.1f C\r\n",
                  g_cache_v1, g_cache_v2, g_cache_v3, g_cache_v4, g_cache_v5, g_cache_temp);
    Bluetooth_Printf("V: %d, %d, %d, %d, %d mV  T: %.1f C\r\n",
                  g_cache_v1, g_cache_v2, g_cache_v3, g_cache_v4, g_cache_v5, g_cache_temp);

    /* MOSFET state + balance state */
    if (g_balance_cell <= 4) {
        Serial_Printf("MOS: CHG=%s DSG=%s  BAL: Cell%d (%.1fs)  I=%.3f A\r\n",
                      (sys_ctrl2 & 1) ? "ON" : "OFF",
                      (sys_ctrl2 & 2) ? "ON" : "OFF",
                      g_balance_cell + 1, g_balance_time, g_current);
        Bluetooth_Printf("MOS: CHG=%s DSG=%s  BAL: Cell%d (%.1fs)  I=%.3f A\r\n",
                      (sys_ctrl2 & 1) ? "ON" : "OFF",
                      (sys_ctrl2 & 2) ? "ON" : "OFF",
                      g_balance_cell + 1, g_balance_time, g_current);
    } else {
        Serial_Printf("MOS: CHG=%s DSG=%s  BAL: OFF  I=%.3f A\r\n",
                      (sys_ctrl2 & 1) ? "ON" : "OFF",
                      (sys_ctrl2 & 2) ? "ON" : "OFF",
                      g_current);
        Bluetooth_Printf("MOS: CHG=%s DSG=%s  BAL: OFF  I=%.3f A\r\n",
                      (sys_ctrl2 & 1) ? "ON" : "OFF",
                      (sys_ctrl2 & 2) ? "ON" : "OFF",
                      g_current);
    }

      /* Fault flags + coulomb counter */
//      Serial_Printf("Flags: OV=%d UV=%d OT=%d UT=%d CHG=%d  "
//                    "Faults: OV=%u UV=%u OT=%u UT=%u SCD=%u OCD=%u XREADY=%u  "
//                    "Ah: chg=%.4f dis=%.4f  SOC=%.1f%%\r\n",
//                    OV_Flag, UV_Flag, OT_Flag, UT_Flag, CHG_Flag,
//                    fault_cnt_ov, fault_cnt_uv, fault_cnt_ot, fault_cnt_ut,
//                    fault_cnt_scd, fault_cnt_ocd, fault_cnt_xready,
//                    charge_Ah, discharge_Ah, soc);
	  Serial_Printf("Ah: chg=%.4f dis=%.4f  SOC=%.1f%%\r\n", charge_Ah, discharge_Ah, soc);
      Bluetooth_Printf("Ah: chg=%.4f dis=%.4f  SOC=%.1f%%\r\n", charge_Ah, discharge_Ah, soc);
      if (ai_ok) {
          if (ai_soc != ai_soc) {     /* NaN check (IEEE754: NaN != NaN) */
              Serial_Printf("AI_SOC: -- (NaN)\r\n");
              Bluetooth_Printf("AI_SOC: -- (NaN)\r\n");
          } else {
              Serial_Printf("AI_SOC: %.2f%%\r\n", ai_soc * 100.0f);
              Bluetooth_Printf("AI_SOC: %.2f%%\r\n", ai_soc * 100.0f);
          }
      }
}

/**
  * @brief  OCV-SOC lookup from 0.05C low-current OCV test (SP20-1 NMC, 25C)
  * @param  cell_mv: per-cell voltage in mV
  * @return SOC in percent (0-100), linear interpolation
  *
  * Data source: ocv_data/11_5_2015_low current OCV test_SP20-1.xlsx
  * Method: 0.05C full discharge then recharge, averaged (dis+chg)
  *         through full range to cancel polarization.
  *  SOC%:  100   90    80    70    60    50    40    30    20    10    0
  *  Avg:   4180  4030  3920  3820  3740  3660  3630  3600  3550  3460  3000
  * Test cell capacity: ~2.04 Ah @ 25C (0.05C avg dis+chg)
  */
static float OCV_to_SOC(float cell_mv)
{
    /* Lookup table: {V_cell(mV), SOC(%)}  -- 0.05C avg dis+chg, 25C */
    static const float ocv_mv[]  = {3000, 3460, 3550, 3600, 3630, 3660, 3740, 3820, 3920, 4030, 4180};
    static const float ocv_soc[] = {0.0f, 10.0f,20.0f,30.0f,40.0f,50.0f,60.0f,70.0f,80.0f,90.0f,100.0f};
    #define OCV_N   (sizeof(ocv_mv) / sizeof(ocv_mv[0]))

    uint8_t i;

    /* Clamp to table bounds */
    if (cell_mv >= ocv_mv[OCV_N - 1]) return 100.0f;
    if (cell_mv <= ocv_mv[0])         return 0.0f;

    /* Linear interpolation between nearest points */
    for (i = 0; i < OCV_N - 1; i++) {
        if (cell_mv >= ocv_mv[i] && cell_mv <= ocv_mv[i + 1]) {
            float t = (cell_mv - ocv_mv[i]) / (ocv_mv[i + 1] - ocv_mv[i]);
            return ocv_soc[i] + t * (ocv_soc[i + 1] - ocv_soc[i]);
        }
    }
    return 50.0f;  /* should never reach here */
}

/**
  * @brief  Precise Ah integration (called every 100ms by TIM6)
  */
void IntegrateCurrent(void)
{
    static const float DT_HOURS_100MS = 0.1f / 3600.0f;  /* 100ms in hours */

    uint8_t reg_error = 0;
    float   current   = 0.0f;
    float   delta_Ah;

    /* Read current from BQ76920 (CC_A returns Amperes, charge=positive) */
    if (CC_A(&current, &reg_error) != 0) {
        return;  /* I2C failure, skip this cycle */
    }
    g_current = current * CC_TRIM;

    /* ---- OCV-based SOC initialization (first run only) ---- */
    if (!soc_from_ocv) {
        uint8_t  reg_err;
        uint16_t v1, v2, v3, v4, v5;
        if (VCC_BT_ALL_MV(&v1, &v2, &v3, &v4, &v5, &reg_err) == 0) {
            float avg_mv = (float)(v1 + v2 + v3 + v4 + v5) / 5.0f;
            soc = OCV_to_SOC(avg_mv);
            g_net_Ah = 0.0f;           /* reset Ah accumulator from OCV baseline */
            charge_Ah = 0.0f;
            discharge_Ah = 0.0f;
            soc_initial  = soc;           /* save OCV baseline */
            soc_from_ocv = 1;
            Serial_Printf("[SOC] OCV init: avg=%.0fmV -> SOC=%.1f%%\r\n", avg_mv, soc);
        }
        return;  /* skip integration this cycle, OCV init just completed */
    }

    /* Ah accumulated this interval: dAh = I(A) * 100ms / 3600s */
    delta_Ah = g_current * DT_HOURS_100MS;
    g_net_Ah += delta_Ah;
    if (delta_Ah > 0.0f) {
        charge_Ah    += delta_Ah;
    } else {
        discharge_Ah += (-delta_Ah);
    }

    /* SOC = soc_initial + (net_Ah / capacity) * 100, clamped 0~100 */
    soc = soc_initial + (g_net_Ah / BAT_CAPACITY_Ah) * 100.0f;
    if (soc > 100.0f) soc = 100.0f;
    if (soc < 0.0f)   soc = 0.0f;
}


/**
  * @brief  TIM6 init: 100ms periodic for Ah integration
  */
void TIM6_Int_Init(void)
{
    TIM_TimeBaseInitTypeDef  TIM_TimeBaseStructure;
    NVIC_InitTypeDef         NVIC_InitStructure;

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_TIM6, ENABLE);

    /* TIM6: 84MHz / 8400 = 10kHz, ARR=1000 -> 100ms */
    TIM_TimeBaseStructure.TIM_Period        = 1000 - 1;
    TIM_TimeBaseStructure.TIM_Prescaler     = 8400 - 1;
    TIM_TimeBaseStructure.TIM_ClockDivision = TIM_CKD_DIV1;
    TIM_TimeBaseStructure.TIM_CounterMode   = TIM_CounterMode_Up;
    TIM_TimeBaseInit(TIM6, &TIM_TimeBaseStructure);

    TIM_ITConfig(TIM6, TIM_IT_Update, ENABLE);

    NVIC_InitStructure.NVIC_IRQChannel                   = TIM6_DAC_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 2;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority        = 0;
    NVIC_InitStructure.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_Init(&NVIC_InitStructure);

    TIM_Cmd(TIM6, ENABLE);
}

/**
  * @brief  TIM6 IRQ: set flag every 100ms
  */
void TIM6_DAC_IRQHandler(void)
{
    if (TIM_GetITStatus(TIM6, TIM_IT_Update) != RESET) {
        TIM_ClearITPendingBit(TIM6, TIM_IT_Update);
        g_integrate_flag = 1;
    }
}

/**
  * @brief  Serial command dispatcher
  */
void ProcessCommand(char *cmd)
{
    uint8_t err;
    char   *token = strtok(cmd, " ");

    if (token == NULL)
        return;

    if      (strcmp(token, "1")      == 0) { PrintAllStatus(); }
    else if (strcmp(token, "2")   == 0) { DSG_ON(&err);   Serial_Printf("DSG ON\r\n");  Bluetooth_Printf("DSG ON\r\n");  }
    else if (strcmp(token, "3")  == 0) { DSG_OFF(&err);  Serial_Printf("DSG OFF\r\n"); Bluetooth_Printf("DSG OFF\r\n"); }
    else if (strcmp(token, "4")   == 0) { CHG_ON(&err);   Serial_Printf("CHG ON\r\n");  Bluetooth_Printf("CHG ON\r\n");  }
    else if (strcmp(token, "5")  == 0) { CHG_OFF(&err);  Serial_Printf("CHG OFF\r\n"); Bluetooth_Printf("CHG OFF\r\n"); }
    else if (strcmp(token, "6")    == 0) {
        scd_ocd_recovered = 0;
        OV_Flag = UV_Flag = OT_Flag = UT_Flag = CHG_Flag = 0;
        Serial_Printf("All flags reset\r\n");
        Bluetooth_Printf("All flags reset\r\n");
    }
    else if (strcmp(token, "7") == 0) {
        if (ai_ok) { Serial_Printf("AI_SOC: %.2f%%\r\n", ai_soc * 100.0f); Bluetooth_Printf("AI_SOC: %.2f%%\r\n", ai_soc * 100.0f); }
        else { Serial_Printf("AI not ready (need 50 samples)\r\n"); Bluetooth_Printf("AI not ready (need 50 samples)\r\n"); }
    }
    else {
        Serial_Printf("Unknown: %s\r\n", token);
        Bluetooth_Printf("Unknown: %s\r\n", token);
    }
}

/**
  * @brief  BMS main entry
  */

/**
  * @brief  Initialize AI network (ST Edge AI Core v4.0)
  */
void AI_Init(void)
{
    stai_return_code rc;
    stai_ptr acts[] = { ai_activations };

    rc = stai_network_init(network_ctx);
    if (rc != STAI_SUCCESS) {
        Serial_Printf("AI init err=%d\r\n", rc);
        return;
    }

    rc = stai_network_set_activations(network_ctx, acts, 1);
    if (rc != STAI_SUCCESS) {
        Serial_Printf("AI set acts err=%d\r\n", rc);
        return;
    }

    Serial_Printf("AI ready (ResNet-GRU-Attention v4.0)\r\n");
}

/**
  * @brief  Feed sensor + run inference (ST Edge AI Core v4.0)
  * @note   Normalization: MinMaxScaler (0,1)
  *         V: (v_mv/1000 - 2.49844) / 1.61120
  *         I: (i_a + 4.00030) / 6.01528
  *         T: t_c / 45.0
  */
void AI_FeedAndInfer(float v_mv, float i_a, float t_c)
{
    float v = v_mv / 1000.0f;
    ai_input_buf[ai_buf_idx][0] = (v - 2.496f) / 1.709f;
    ai_input_buf[ai_buf_idx][1] = (i_a + 4.00030f) / 6.01528f;
    ai_input_buf[ai_buf_idx][2] = t_c / 45.0f;
    ai_buf_idx++;
    if (ai_buf_idx >= 50) {
        ai_buf_idx = 0;
        ai_buf_full = 1;
    }
    if (!ai_buf_full) return;

    /* Reorder: oldest sample first */
    static float in_data[50][3];
    uint8_t p = ai_buf_idx;
    for (uint8_t j = 0; j < 50; j++) {
        in_data[j][0] = ai_input_buf[p][0];
        in_data[j][1] = ai_input_buf[p][1];
        in_data[j][2] = ai_input_buf[p][2];
        p = (p + 1) % 50;
    }

    /* Clamp inputs to [0,1] to prevent GRU/Attention numerical overflow */
    for (uint8_t j = 0; j < 50; j++) {
        if (in_data[j][0] < 0.0f) in_data[j][0] = 0.0f;
        if (in_data[j][0] > 1.0f) in_data[j][0] = 1.0f;
        if (in_data[j][1] < 0.0f) in_data[j][1] = 0.0f;
        if (in_data[j][1] > 1.0f) in_data[j][1] = 1.0f;
        if (in_data[j][2] < 0.0f) in_data[j][2] = 0.0f;
        if (in_data[j][2] > 1.0f) in_data[j][2] = 1.0f;
    }

    /* Zero activations and copy input to activations buffer
       (input[0] aliases with activations[0] after set_activations) */
    memset(ai_activations, 0, STAI_NETWORK_ACTIVATIONS_SIZE);

    /* Write input data to input buffer (activations[0]) */
    float *input_ptr = (float *)ai_activations;
    for (uint8_t j = 0; j < 50; j++) {
        input_ptr[j * 3 + 0] = in_data[j][0];
        input_ptr[j * 3 + 1] = in_data[j][1];
        input_ptr[j * 3 + 2] = in_data[j][2];
    }

    /* Run inference */
    stai_return_code rc = stai_network_run(network_ctx, STAI_MODE_SYNC);
    if (rc == STAI_SUCCESS) {
        /* Output is at activations[0] (set_activations aliases output to activations[0]) */
        ai_soc = *(float *)ai_activations;
        ai_soc += 0.23f;  // 输出偏差校正 (+23%)
        if (ai_soc < 0.0f) ai_soc = 0.0f;
        if (ai_soc > 1.0f) ai_soc = 1.0f;
        ai_ok = 1;
    } else {
        ai_ok = 0;
    }
}
int main(void)
{
    uint8_t reg_error    = 0;
    uint8_t sys_stat     = 0;
    uint8_t loop_counter = 0;
    uint8_t ch;

    /* ---- Hardware Init ---- */
    NVIC_PriorityGroupConfig(NVIC_PriorityGroup_2);
    delay_init(168);                    /* SysTick @ 168MHz          */


    /* Enable FPU (Cortex-M4) */
    SCB->CPACR |= ((3UL << 10*2)|(3UL << 11*2));  /* CP10/CP11 full access */

    /* IWDG: 4s timeout, LSI ~32kHz, prescaler=256, reload=500 */
    IWDG_WriteAccessCmd(IWDG_WriteAccess_Enable);
    IWDG_SetPrescaler(IWDG_Prescaler_256);         /* 32kHz/256 = 125Hz */
    IWDG_SetReload(500);                           /* 500/125 = 4s */
    IWDG_ReloadCounter();
    IWDG_Enable();
    Serial_Init();                      /* USART1 115200bps          */
    Bluetooth_Init();                   /* USART2 9600bps BT debug   */
    MyI2C_Init();                       /* I2C PB6/PB7               */
    LED_Init();                         /* 6ch LED PB10~PB15         */
    TIM6_Int_Init();                    /* 100ms Ah integration timer */
    Delay_ms(10);

    /* ---- BQ76920 Init ---- */
    while (BQ76920_Init(&reg_error) != 0) {
        Serial_Printf("BQ76920 init retry...\r\n");
        Delay_ms(500);
    }
    Serial_Printf("BQ76920 initialized\r\n");

    AI_Init();
    /* Clear latched fault bits from power-up */
    if (BQ76920_ReadReg(BQ76920_SYS_STAT, &sys_stat)
            && (sys_stat & 0x9F)) {
        BQ76920_WriteReg(BQ76920_SYS_STAT, sys_stat & 0x9F);
    }

    /* Enable charge/discharge MOSFETs */
    if (Enable_FETs() != 0) {
        Serial_Printf("Enable FETs failed!\r\n");
        while (1);
    }
    Serial_Printf("FETs enabled, BMS ready\r\n");
    Serial_Printf("Commands: 1=Status 2/3=DSG 4/5=CHG 6=RESET\r\n");

    /* ================================================================ */
    /*  Main loop (10ms period)                                        */
    /* ================================================================ */
    while (1)
    {
        /* 1. Poll BQ76920 hardware fault register */
        Poll_SYS_STAT();

        /* 1b. Read all sensor values once per loop (cache for all consumers) */
        {
            uint8_t _reg_err = 0;
            float _temp = 0.0f;
            VCC_BT_ALL_MV(&g_cache_v1, &g_cache_v2, &g_cache_v3, &g_cache_v4, &g_cache_v5, &_reg_err);
            if (TemperaTure_TS1(&_temp, &_reg_err) == 0) {
                g_cache_temp = _temp;
            }
            /* 读失败则保持上次有效值，不更新 g_cache_temp */
        }

        /* 2. Check protection thresholds (set flags, MOS handled later) */
        OV_State_Function(&OV_Flag);
        UV_State_Function(&UV_Flag);
        OT_State_Function(&OT_Flag);
        UT_State_Function(&UT_Flag);

        /* 3. Detect charge/discharge state */
        CHG_State_Function(&CHG_Flag, &g_current);

        /* 4. Periodic status print (~1 second) */
        if (++loop_counter >= PRINT_INTERVAL) {
            loop_counter = 0;
            PrintAllStatus();
            AI_FeedAndInfer((float)(g_cache_v1 + g_cache_v2 + g_cache_v3 + g_cache_v4 + g_cache_v5) / 5.0f, g_current, g_cache_temp);
        }

        /* 5. Check fault recovery conditions */
        OV_State_Check_Function(&OV_Flag);
        UV_State_Check_Function(&UV_Flag);
        OT_State_Check_Function(&OT_Flag);
        UT_State_Check_Function(&UT_Flag);
        CHG_State_Clear_Function(&CHG_Flag, &g_current);

        /* 6. Restore MOSFETs based on flag combination */
        Flag_State_Function(&OV_Flag, &UV_Flag, &OT_Flag, &UT_Flag,
                            &g_current);

        /* 7. Cell balancing (charge & discharge, disabled during faults) */
        uint8_t balance_enable = (OV_Flag == 0 && UV_Flag == 0 && OT_Flag == 0 && UT_Flag == 0) ? 1 : 0;
        VD_Open_Function(balance_enable);

        /* 8. Ah integration (100ms via TIM6) */
        if (g_integrate_flag) {
            g_integrate_flag = 0;
            IntegrateCurrent();
        }

        /* 9. Serial command processing */
        if (Serial_GetRxFlag()) {
            ch = Serial_GetRxData();
            if (ch == '\n' || ch == '\r') {
                if (cmd_index > 0) {
                    cmd_buffer[cmd_index] = '\0';
                    ProcessCommand(cmd_buffer);
                    cmd_index = 0;
                }
            } else if (cmd_index < CMD_BUF_SIZE - 1) {
                cmd_buffer[cmd_index++] = ch;
            } else {
                cmd_index = 0;          /* Buffer overflow, reset */
            }
        }

        /* 10. Bluetooth command processing */
        if (Bluetooth_GetRxFlag()) {
            ch = Bluetooth_GetRxData();
            if (ch == '\n' || ch == '\r') {
                if (bt_cmd_index > 0) {
                    bt_cmd_buffer[bt_cmd_index] = '\0';
                    ProcessCommand(bt_cmd_buffer);
                    bt_cmd_index = 0;
                }
            } else if (bt_cmd_index < CMD_BUF_SIZE - 1) {
                bt_cmd_buffer[bt_cmd_index++] = ch;
            } else {
                bt_cmd_index = 0;
            }
        }

        IWDG_ReloadCounter();                /* Feed watchdog */
            Delay_ms(TASK_PERIOD_MS);
    }
}
