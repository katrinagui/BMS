/**
 * @file    MyI2C.h
 * @brief   Software I2C interface used by the BQ76920 driver.
 */
#ifndef BMS_MY_I2C_H
#define BMS_MY_I2C_H

#include <stdint.h>

void MyI2C_Init(void);
void MyI2C_Start(void);
void MyI2C_Stop(void);
void MyI2C_SendByte(uint8_t byte);
uint8_t MyI2C_ReceiveByte(void);
void MyI2C_SendAck(uint8_t nack);
uint8_t MyI2C_ReceiveAck(void);

/* Returns 1 when both bus lines are released after recovery, otherwise 0. */
uint8_t MyI2C_BusReset(void);

#endif /* BMS_MY_I2C_H */
