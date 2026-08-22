/**
 * @file    MY_hanshu.h
 * @brief   Software protection decisions and passive balancing control.
 */
#ifndef BMS_PROTECTION_H
#define BMS_PROTECTION_H

#include <stdint.h>

uint8_t OV_State_Function(uint8_t *ov_flag);
uint8_t UV_State_Function(uint8_t *uv_flag);
uint8_t OT_State_Function(uint8_t *ot_flag);
uint8_t UT_State_Function(uint8_t *ut_flag);

uint8_t OV_State_Check_Function(uint8_t *ov_flag);
uint8_t UV_State_Check_Function(uint8_t *uv_flag);
uint8_t OT_State_Check_Function(uint8_t *ot_flag);
uint8_t UT_State_Check_Function(uint8_t *ut_flag);

uint8_t CHG_State_Function(uint8_t *charge_flag, float *current_a);
uint8_t CHG_State_Clear_Function(uint8_t *charge_flag, float *current_a);

uint8_t VD_Open_Function(uint8_t enable);
uint8_t Disable_FETs(void);
uint8_t Enable_FETs(void);
void Manual_Intervention(const char *reason);

/* 0..4 identifies the balanced cell; 0xFF means balancing is off. */
extern uint8_t g_balance_cell;
extern float g_balance_time;

#endif /* BMS_PROTECTION_H */
