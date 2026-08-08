#ifndef __BQ76920_H
#define __BQ76920_H

//#include "stm32f10x.h"
#include "stm32f4xx.h"       

uint8_t CRC8(uint8_t *ptr, uint8_t len, uint8_t key);
uint8_t BQ76920_WriteReg(uint8_t RegAddress, uint8_t Data);
uint8_t BQ76920_ReadReg(uint8_t RegAddress, uint8_t *pData);
uint8_t BQ76920_Init(uint8_t *reg_error);
uint8_t VCC_BT_ALL_MV (uint16_t *vcc_0 , uint16_t *vcc_1, uint16_t *vcc_2,uint16_t *vcc_3, uint16_t *vcc_4 ,uint8_t *reg_error);
void VCC_BT_ALL_RAW (uint16_t *vcc_0_raw , uint16_t *vcc_1_raw, uint16_t *vcc_2_raw,uint16_t *vcc_3_raw, uint16_t *vcc_4_raw);
void VCC_BAT_RAW (uint16_t *bat);
uint8_t VCC_BAT_MV (uint16_t *bat, uint8_t *reg_error);
uint8_t TemperaTure_TS1 (float *ts1 , uint8_t *reg_error);
uint8_t CC_A(float *CC_A , uint8_t *reg_error);
uint8_t CC_RAW_1(int16_t *CC_raw);
uint8_t DSG_ON (uint8_t *reg_error);
uint8_t DSG_OFF(uint8_t *reg_error) ;
uint8_t CHG_ON(uint8_t *reg_error);
uint8_t CHG_OFF(uint8_t *reg_error);
uint8_t cell_status_raw_all (uint8_t *reg_error);
uint8_t cell_1_on (uint8_t *reg_error);
uint8_t cell_1_off (uint8_t *reg_error);
uint8_t cell_2_on (uint8_t *reg_error);
uint8_t cell_2_off (uint8_t *reg_error);
uint8_t cell_3_on (uint8_t *reg_error);
uint8_t cell_3_off (uint8_t *reg_error);
uint8_t cell_4_on (uint8_t *reg_error);
uint8_t cell_4_off (uint8_t *reg_error);
uint8_t cell_5_on (uint8_t *reg_error);
uint8_t cell_5_off (uint8_t *reg_error);
uint8_t BQ76920_Init_NoFET_NoCC(uint8_t *reg_error);
uint8_t CC_Ready_Enable(uint8_t *reg_error);




void BQ76920_GetOffset(void);

#endif

