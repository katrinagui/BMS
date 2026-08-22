/**
 * @file    DMA.h
 * @brief   DMA transport for USART1 and USART2.
 */
#ifndef BMS_DMA_H
#define BMS_DMA_H

#include "stm32f4xx.h"

#include "FreeRTOS.h"
#include "task.h"

/* Both UARTs use 512-byte circular RX buffers (44.4 ms at 115200 baud). */
#define DMA_UART_RX_BUFFER_SIZE 512U

void DMA_SetCommNotifyTask(TaskHandle_t task);
void DMA_NotifyCommTaskFromISR(void);

void DMA_USART1_Init(void);
uint8_t DMA_USART1_Transmit(const uint8_t *data, uint16_t length);
void DMA_USART1_TransmitBlocking(const uint8_t *data, uint16_t length);
uint8_t DMA_USART1_IsTxBusy(void);
uint16_t DMA_USART1_Read(uint8_t *data, uint16_t capacity);
uint32_t DMA_USART1_GetTxErrorCount(void);
uint32_t DMA_USART1_GetRxErrorCount(void);
uint32_t DMA_USART1_GetRxOverflowCount(void);

void DMA_USART2_Init(void);
uint8_t DMA_USART2_Transmit(const uint8_t *data, uint16_t length);
void DMA_USART2_TransmitBlocking(const uint8_t *data, uint16_t length);
uint8_t DMA_USART2_IsTxBusy(void);
uint16_t DMA_USART2_Read(uint8_t *data, uint16_t capacity);
uint32_t DMA_USART2_GetTxErrorCount(void);
uint32_t DMA_USART2_GetRxErrorCount(void);
uint32_t DMA_USART2_GetRxOverflowCount(void);

#endif /* BMS_DMA_H */
