/**
 * @file    Bluetooth.h
 * @brief   USART2 Bluetooth driver (PA2/TX, PA3/RX)
 * @chip    STM32F407VET6
 * @note    9600bps, interrupt RX
 */
#ifndef __BLUETOOTH_H
#define __BLUETOOTH_H

#include "stm32f4xx.h"
#include <stdio.h>
#include <stdarg.h>

void Bluetooth_Init(void);
void Bluetooth_SendByte(uint8_t Byte);
void Bluetooth_SendArray(uint8_t *Array, uint16_t Length);
void Bluetooth_SendString(char *String);
void Bluetooth_SendNumber(uint32_t Number, uint8_t Length);
void Bluetooth_Printf(char *format, ...);
void Bluetooth_ProcessTx(void);
uint8_t Bluetooth_GetRxFlag(void);
uint8_t Bluetooth_GetRxData(void);
uint32_t Bluetooth_GetRxOverflowCount(void);
uint32_t Bluetooth_GetTxDropCount(void);

#endif
