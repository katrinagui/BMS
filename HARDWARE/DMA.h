/**
 * @file    DMA.h
 * @brief   Interrupt-driven DMA transmit driver for USART1 and USART2.
 */
#ifndef __DMA_H
#define __DMA_H

#include "stm32f4xx.h"

#include "FreeRTOS.h"
#include "task.h"

void DMA_SetTxNotifyTask(TaskHandle_t task);

void DMA_USART1_TX_Init(void);
uint8_t DMA_USART1_Transmit(uint8_t *data, uint16_t length);
void DMA_USART1_TransmitBlocking(uint8_t *data, uint16_t length);
uint8_t DMA_USART1_IsTxBusy(void);
uint32_t DMA_USART1_GetErrorCount(void);

void DMA_USART2_TX_Init(void);
uint8_t DMA_USART2_Transmit(uint8_t *data, uint16_t length);
void DMA_USART2_TransmitBlocking(uint8_t *data, uint16_t length);
uint8_t DMA_USART2_IsTxBusy(void);
uint32_t DMA_USART2_GetErrorCount(void);

#endif /* __DMA_H */
