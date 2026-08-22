/**
 * @file    Bluetooth.h
 * @brief   USART2 Bluetooth port interface.
 */
#ifndef BMS_BLUETOOTH_H
#define BMS_BLUETOOTH_H

#include "stm32f4xx.h"

void Bluetooth_Init(void);
void Bluetooth_SendArray(const uint8_t *data, uint16_t length);
void Bluetooth_SendString(const char *string);
void Bluetooth_Printf(const char *format, ...);
void Bluetooth_ProcessTx(void);
uint16_t Bluetooth_Read(uint8_t *data, uint16_t capacity);
uint32_t Bluetooth_GetRxOverflowCount(void);
uint32_t Bluetooth_GetRxErrorCount(void);
uint32_t Bluetooth_GetTxDropCount(void);

#endif /* BMS_BLUETOOTH_H */
