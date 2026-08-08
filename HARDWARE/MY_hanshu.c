/**
 * @file    MY_hanshu.c
 * @brief   BMS protection & balancing logic
 * @chip    STM32F407VET6 + BQ76920
 * @note    OV/UV/OT/UT protection, charge detection, odd/even balancing
 */
#include "stm32f4xx.h"
#include "BQ76920_Reg.h"
#include "BQ76920.h"
#include "MyI2C.h"
#include "Serial.h"
#include "Delay.h"
#include "math.h" 
#include "LED.h"

extern void Bms_RequestFaultLockout(const char *reason);

// 保护阈值和故障计数定义在 main.c 中，此处通过 extern 引用

/* Global sensor cache (updated once per main loop in main.c) */
extern uint16_t g_cache_v1, g_cache_v2, g_cache_v3, g_cache_v4, g_cache_v5;
extern float    g_cache_temp;



/* Fault counters (defined in main.c) */
extern uint16_t fault_cnt_ov, fault_cnt_uv, fault_cnt_ot, fault_cnt_ut;
extern uint16_t fault_cnt_scd, fault_cnt_ocd, fault_cnt_xready;

/* Balance status (for serial monitoring) */
uint8_t g_balance_cell = 0xFF;  // 当前均衡电芯索引 0-4, 0xFF=无均衡
float g_balance_time = 0.0f;    // 当前均衡持续时间（秒）

uint8_t Disable_FETs(void) {
    uint8_t status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, 0x00);
    if (status == 0) {
        Serial_Printf("Disable FETs failed\r\n");
        return 1;
    }
    return 0;
}
uint8_t Enable_FETs(void) {
    // 进入关断模式 + 开启CHG和DSG (SYS_CTRL2 = 0x43)
    uint8_t status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, 0x43);
    if (status == 0) {
        Serial_Printf("Enable FETs failed\r\n");
        return 1;
    }
    return 0;
}

void Manual_Intervention(const char* reason) {
    Disable_FETs();
    LED6_ON();          // 点亮LED6指示人工干预
    Serial_Printf("FATAL: %s, need manual reset!\r\n", reason);
    Bms_RequestFaultLockout(reason);
}


uint8_t OV_State_Function (uint8_t *OV_Flag){
    uint8_t Flag;
    uint8_t status = 0;
    uint8_t reg_error = 0;
    uint16_t BAT = 4195; //过压阈值，单位mV

    Flag = *OV_Flag;
    if(Flag == 1){
        return 0;
    }
    if (g_cache_v1 > BAT || g_cache_v2 > BAT || g_cache_v3 > BAT || g_cache_v4 > BAT || g_cache_v5 > BAT) {
        *OV_Flag = 1; fault_cnt_ov++;
        status = CHG_OFF(&reg_error);
        if(status == 1){
            Serial_Printf("Errora_Reg:0x%02X\r\n",reg_error);
            Manual_Intervention("OV_State_Function: CHG_OFF failed");
        } 
    }
    return 0 ;
}

uint8_t UV_State_Function (uint8_t *UV_Flag){
    uint8_t Flag;
    uint8_t status = 0;
    uint8_t reg_error = 0;
    uint16_t BAT = 2515; //欠压阈值，单位mV

    Flag = *UV_Flag;
    if(Flag == 1){
        return 0;
    }
    if (g_cache_v1 < BAT || g_cache_v2 < BAT || g_cache_v3 < BAT || g_cache_v4 < BAT || g_cache_v5 < BAT) {
        *UV_Flag = 1; fault_cnt_uv++;
        status = DSG_OFF(&reg_error);   // 欠压时切断放电
        if(status == 1){
            Serial_Printf("Errora_Reg:0x%02X\r\n",reg_error);
            Manual_Intervention("UV_State_Function: DSG_OFF failed");
        } 
    }
    return 0 ;
}

uint8_t OT_State_Function (uint8_t *OT_Flag){
    uint8_t Flag;
    uint8_t status = 0;
    uint8_t reg_error = 0;
    float OT_TEMP = 60.0f; //过温保护阈值

    Flag = *OT_Flag;
    if(Flag == 1){
        return 0;
    }

    if(g_cache_temp > OT_TEMP){
        *OT_Flag = 1; fault_cnt_ot++;
        status = DSG_OFF(&reg_error);  
        if(status == 1){
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("OT_State_Function: DSG_OFF failed");
        }
        status = CHG_OFF(&reg_error);   
        if(status == 1){
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("OT_State_Function: CHG_OFF failed");
        }
    }

    return 0;
}


uint8_t UT_State_Function (uint8_t *UT_Flag){
    uint8_t Flag;
    uint8_t status = 0;
    uint8_t reg_error = 0;
    float UT_TEMP = -10.0f;    //欠温保护阈值

    Flag = *UT_Flag;
    if(Flag == 1){
        return 0;
    }

    if(g_cache_temp < UT_TEMP){
        *UT_Flag = 1; fault_cnt_ut++;
        status = DSG_OFF(&reg_error);   
        if(status == 1){
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("UT_State_Function: DSG_OFF failed");
        }
        status = CHG_OFF(&reg_error);   
        if(status == 1){
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("UT_State_Function: CHG_OFF failed");
        }
    }

    return 0;
}

uint8_t CHG_State_Function(uint8_t *CHG_Flag, float *CC_A) {
    uint8_t Flag;
    float CC;

    Flag = *CHG_Flag;
    if (Flag == 1) {
        return 0;
    }

    CC = *CC_A;
    float CHG_TH = 0.01f;
    if (CC > CHG_TH) {
        *CHG_Flag = 1;
    }

    return 0;
}

uint8_t OV_State_Check_Function(uint8_t *OV_Flag) {
    if (*OV_Flag == 1) {
        uint16_t OV_RECOVERY = 4100;
        if (g_cache_v1 <= OV_RECOVERY && g_cache_v2 <= OV_RECOVERY && g_cache_v3 <= OV_RECOVERY && g_cache_v4 <= OV_RECOVERY && g_cache_v5 <= OV_RECOVERY) {
            *OV_Flag = 0;
            if (BQ76920_WriteReg(BQ76920_SYS_STAT, (1 << 2)) == 0) {
                Serial_Printf("Clear OV bit failed\r\n");
                Manual_Intervention("OV_State_Check_Function: clear OV bit failed");
            }
            uint8_t sys_stat;
            if (BQ76920_ReadReg(BQ76920_SYS_STAT, &sys_stat) != 0 && (sys_stat & (1 << 2)) != 0) {
                Serial_Printf("OV bit still set after clear\r\n");
                Manual_Intervention("OV_State_Check_Function: OV bit still set");
            }
        }
    }
    return 0;
}

uint8_t UV_State_Check_Function(uint8_t *UV_Flag) {
    if (*UV_Flag == 1) {
        uint16_t UV_RECOVERY = 3000;
        if (g_cache_v1 >= UV_RECOVERY && g_cache_v2 >= UV_RECOVERY && g_cache_v3 >= UV_RECOVERY && g_cache_v4 >= UV_RECOVERY && g_cache_v5 >= UV_RECOVERY) {
            *UV_Flag = 0;
            if (BQ76920_WriteReg(BQ76920_SYS_STAT, (1 << 3)) == 0) {
                Serial_Printf("Clear UV bit failed\r\n");
                Manual_Intervention("UV_State_Check_Function: clear UV bit failed");
            }
            uint8_t sys_stat;
            if (BQ76920_ReadReg(BQ76920_SYS_STAT, &sys_stat) != 0 && (sys_stat & (1 << 3)) != 0) {
                Serial_Printf("UV bit still set after clear\r\n");
                Manual_Intervention("UV_State_Check_Function: UV bit still set");
            }
        }
    }
    return 0;
}

uint8_t OT_State_Check_Function(uint8_t *OT_Flag) {
    if (*OT_Flag == 1) {
        float OT_RECOVERY = 55.0f;
        if (g_cache_temp <= OT_RECOVERY) {
            *OT_Flag = 0;
        }
    }
    return 0;
}

uint8_t UT_State_Check_Function(uint8_t *UT_Flag) {
    if (*UT_Flag == 1) {
        float UT_RECOVERY = -5.0f;
        if (g_cache_temp >= UT_RECOVERY) {
            *UT_Flag = 0;
        }
    }
    return 0;
}

uint8_t CHG_State_Clear_Function(uint8_t *CHG_Flag, float *CC_A) {
    if (*CHG_Flag == 1) {
        float current = *CC_A;
        float CHG_STOP_THRESHOLD = 0.00f;
        if (current <= CHG_STOP_THRESHOLD) {
            *CHG_Flag = 0;
        }
    }
    return 0;
}

uint8_t Flag_State_Function(uint8_t *OV_Flag, uint8_t *UV_Flag, uint8_t *OT_Flag, uint8_t *UT_Flag ,float *CC_A ) {
    uint8_t OV_Flag_State = *OV_Flag;
    uint8_t UV_Flag_State = *UV_Flag;
    uint8_t OT_Flag_State = *OT_Flag;
    uint8_t UT_Flag_State = *UT_Flag;
    uint8_t status = 0;
    uint8_t reg_error = 0;
		float g_current;
		g_current = *CC_A;
    uint8_t code = (OT_Flag_State << 3) | (UT_Flag_State << 2) | (OV_Flag_State << 1) | (UV_Flag_State);

    uint8_t case_type = 0;
    switch (code) {
        case 0x00: case_type = 1; break;
        case 0x02: case_type = 2; break;
        case 0x01: case_type = 3; break;
        default:   case_type = 4; break;
    }

    // ========== 原始MOS控制逻辑 ==========
    if (case_type == 1) {
        status = CHG_ON(&reg_error);
        if (status == 1) {
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("Flag_State_Function: CHG_ON failed");
        }
        status = DSG_ON(&reg_error);
        if (status == 1) {
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("Flag_State_Function: DSG_ON failed");
        }
    } else if (case_type == 2) {
        status = DSG_ON(&reg_error);
        if (status == 1) {
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("Flag_State_Function: DSG_ON failed");
        }
    } else if (case_type == 3) {
        status = CHG_ON(&reg_error);
        if (status == 1) {
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("Flag_State_Function: CHG_ON failed");
        }
    } else if (case_type == 4) {
        status = CHG_OFF(&reg_error);
        if (status == 1) {
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("Flag_State_Function: CHG_OFF failed");
        }
        status = DSG_OFF(&reg_error);
        if (status == 1) {
            Serial_Printf("Errora_Reg:0x%02X\r\n", reg_error);
            Manual_Intervention("Flag_State_Function: DSG_OFF failed");
        }
    }

    // ========== 异常状态下电压正常时的强制开启逻辑 ==========
    // 直接使用全局的电流值 g_current（减少再次调用 CC_A 函数指针）
    uint8_t need_force_all = 0;

    // 充电/放电模式判断：
    // case_type == 3 : 仅充电模式（只有 CHG ON, DSG OFF）
    // case_type == 2 : 仅放电模式（只有 DSG ON, CHG OFF）
    if (case_type == 3 && g_current > 0.01f) {
        need_force_all = 1;   // 充电电流 > 0.01A，说明需要强制开启所有 MOS
    } else if (case_type == 2 && g_current < -0.1f) {
        need_force_all = 1;   // 放电电流 < -0.1A，说明需要强制开启所有 MOS
    }

    if (need_force_all) {
        // 1. 清除 SYS_STAT 所有故障标志（写 1 清除）
        if (BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFF) != 1) {
            Serial_Printf("Failed to clear SYS_STAT flags\r\n");
        } else {
            // 2. 清除软件标志位
            *OV_Flag = 0;
            *UV_Flag = 0;
            *OT_Flag = 0;
            *UT_Flag = 0;

            // 3. 短暂延时确保硬件标志清除生效
            Delay_ms(10);

            // 4. 强制开启全部 MOS（CHG_ON/DSG_ON 内部会判断当前状态，避免重复开启）
            status = CHG_ON(&reg_error);
            if (status == 1) {
                Serial_Printf("Force CHG_ON failed: 0x%02X\r\n", reg_error);
            }
            status = DSG_ON(&reg_error);
            if (status == 1) {
                Serial_Printf("Force DSG_ON failed: 0x%02X\r\n", reg_error);
            }

            Serial_Printf("Forced all MOS on (I=%.3fA, mode=%s)\r\n",
                          g_current, (case_type == 3) ? "charge-only" : "discharge-only");
        }
    }

    return 0;
}

uint8_t VD_Open_Function(uint8_t enable) {
    uint8_t reg_error = 0;
    uint8_t status = 0;
    static uint8_t current_target = 0xFF;  // 当前均衡目标电芯索引，0xFF表示无
    /* BmsControlTask calls this function every 250 ms. */
    static uint16_t balance_hold_cnt = 0;
    #define BALANCE_HOLD_COUNTS 4U

    if (enable == 0) {
        // 故障状态下关闭所有均衡
        current_target = 0xFF;
        balance_hold_cnt = 0;
        status = cell_1_off(&reg_error); if (status) { Serial_Printf("cell_1_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_1_off failed"); } LED1_OFF();
        status = cell_2_off(&reg_error); if (status) { Serial_Printf("cell_2_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_2_off failed"); } LED2_OFF();
        status = cell_3_off(&reg_error); if (status) { Serial_Printf("cell_3_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_3_off failed"); } LED3_OFF();
        status = cell_4_off(&reg_error); if (status) { Serial_Printf("cell_4_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_4_off failed"); } LED4_OFF();
        status = cell_5_off(&reg_error); if (status) { Serial_Printf("cell_5_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_5_off failed"); } LED5_OFF();
        return 0;
    }

    uint16_t cell[5]; cell[0]=g_cache_v1; cell[1]=g_cache_v2; cell[2]=g_cache_v3; cell[3]=g_cache_v4; cell[4]=g_cache_v5;
    uint16_t VD_TH = 20;

    // 动态选择电压最高的电芯
    uint8_t max_idx = 0;
    for (uint8_t i = 1; i < 5; i++) {
        if (cell[i] > cell[max_idx]) max_idx = i;
    }

    // 找次高电压
    uint16_t second_max = 0;
    for (uint8_t i = 0; i < 5; i++) {
        if (i != max_idx && cell[i] > second_max) second_max = cell[i];
    }

    // 只有当最高电压超过次高电压 VD_TH 以上时才均衡
    uint8_t need_balance = 0;
    if (cell[max_idx] > second_max + VD_TH) {
        need_balance = 1;
    }

    // 时间管理：保持均衡目标至少 1 秒（使用主循环计数器）
    if (need_balance) {
        if (current_target == 0xFF) {
            // 首次开始均衡
            current_target = max_idx;
            balance_hold_cnt = 0;
        } else if (current_target != max_idx) {
            // 目标改变，检查是否已过最小时间
            if (balance_hold_cnt >= BALANCE_HOLD_COUNTS) {
                // 已过1秒，切换目标
                current_target = max_idx;
                balance_hold_cnt = 0;
            }
            // 否则保持原目标不变（未到1秒）
        }
        // 递增计数器
        if (balance_hold_cnt < BALANCE_HOLD_COUNTS) {
            balance_hold_cnt++;
        }
    } else {
        // 不需要均衡，清除目标
        current_target = 0xFF;
        balance_hold_cnt = 0;
    }

    // 根据 current_target 控制均衡开关
    for (uint8_t i = 0; i < 5; i++) {
        uint8_t on_status, off_status;
        if (i == current_target) {
            switch (i) {
                case 0: on_status = cell_1_on(&reg_error); if (on_status) { Serial_Printf("cell_1_on err\r\n"); Manual_Intervention("VD_Open_Function: cell_1_on failed"); } LED1_ON(); break;
                case 1: on_status = cell_2_on(&reg_error); if (on_status) { Serial_Printf("cell_2_on err\r\n"); Manual_Intervention("VD_Open_Function: cell_2_on failed"); } LED2_ON(); break;
                case 2: on_status = cell_3_on(&reg_error); if (on_status) { Serial_Printf("cell_3_on err\r\n"); Manual_Intervention("VD_Open_Function: cell_3_on failed"); } LED3_ON(); break;
                case 3: on_status = cell_4_on(&reg_error); if (on_status) { Serial_Printf("cell_4_on err\r\n"); Manual_Intervention("VD_Open_Function: cell_4_on failed"); } LED4_ON(); break;
                case 4: on_status = cell_5_on(&reg_error); if (on_status) { Serial_Printf("cell_5_on err\r\n"); Manual_Intervention("VD_Open_Function: cell_5_on failed"); } LED5_ON(); break;
            }
        } else {
            switch (i) {
                case 0: off_status = cell_1_off(&reg_error); if (off_status) { Serial_Printf("cell_1_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_1_off failed"); } LED1_OFF(); break;
                case 1: off_status = cell_2_off(&reg_error); if (off_status) { Serial_Printf("cell_2_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_2_off failed"); } LED2_OFF(); break;
                case 2: off_status = cell_3_off(&reg_error); if (off_status) { Serial_Printf("cell_3_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_3_off failed"); } LED3_OFF(); break;
                case 3: off_status = cell_4_off(&reg_error); if (off_status) { Serial_Printf("cell_4_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_4_off failed"); } LED4_OFF(); break;
                case 4: off_status = cell_5_off(&reg_error); if (off_status) { Serial_Printf("cell_5_off err\r\n"); Manual_Intervention("VD_Open_Function: cell_5_off failed"); } LED5_OFF(); break;
            }
        }
    }

    // 同步均衡状态到全局变量（供串口监控）
    g_balance_cell = current_target;
    g_balance_time = (current_target != 0xFF) ?
                     (balance_hold_cnt * 0.25f) : 0.0f;

    return 0;
}


