/**
 * @file    Serial.h
 * @brief   USART1 debug port interface.
 */
#ifndef BMS_SERIAL_H
#define BMS_SERIAL_H

#include "stm32f4xx.h"

#include <stdio.h>

void Serial_Init(void);
void Serial_SendArray(const uint8_t *data, uint16_t length);
void Serial_SendString(const char *string);
void Serial_Printf(const char *format, ...);
void Serial_ProcessTx(void);
uint16_t Serial_Read(uint8_t *data, uint16_t capacity);
uint32_t Serial_GetRxOverflowCount(void);
uint32_t Serial_GetRxErrorCount(void);
uint32_t Serial_GetTxDropCount(void);

/* Keil C library output hook. */
int fputc(int character, FILE *stream);

#endif /* BMS_SERIAL_H */
