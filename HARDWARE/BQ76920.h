/**
 * @file    BQ76920.h
 * @brief   BQ76920 AFE driver interface.
 */
#ifndef BMS_BQ76920_H
#define BMS_BQ76920_H

#include <stdint.h>

/* Register I/O uses 1=success and 0=failure for legacy call compatibility. */
uint8_t BQ76920_WriteReg(uint8_t register_address, uint8_t data);
uint8_t BQ76920_ReadReg(uint8_t register_address, uint8_t *data);

/* High-level operations use 0=success and nonzero=failure. */
uint8_t BQ76920_Init(uint8_t *register_error);
uint8_t BQ76920_Init_NoFET_NoCC(uint8_t *register_error);
uint8_t VCC_BT_ALL_MV(uint16_t *cell_1_mv,
                      uint16_t *cell_2_mv,
                      uint16_t *cell_3_mv,
                      uint16_t *cell_4_mv,
                      uint16_t *cell_5_mv,
                      uint8_t *register_error);
uint8_t TemperaTure_TS1(float *temperature_c, uint8_t *register_error);
uint8_t CC_A(float *current_a, uint8_t *register_error);

uint8_t DSG_ON(uint8_t *register_error);
uint8_t DSG_OFF(uint8_t *register_error);
uint8_t CHG_ON(uint8_t *register_error);
uint8_t CHG_OFF(uint8_t *register_error);
uint8_t BQ76920_SetFetState(uint8_t charge_enabled,
                            uint8_t discharge_enabled,
                            uint8_t *register_error);
uint8_t BQ76920_SetBalanceMask(uint8_t balance_mask,
                               uint8_t *register_error);

#endif /* BMS_BQ76920_H */
