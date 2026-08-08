/**
 * @file    DMA.h
 * @brief   Simple blocking DMA for USART1/USART2 TX (STM32F407)
 * @note    USART1_TX: DMA2 Stream 7, Channel 4
 *          USART2_TX: DMA1 Stream 6, Channel 4
 *          Per STM32F407 RM0090 Table 43/44 DMA request mapping.
 *          Transmit() copies data to internal buffer, starts DMA,
 *          and blocks until the last byte is on the wire.
 *          No ISR required — uses polling on TCIF + USART_TC.
 */
#ifndef __DMA_H
#define __DMA_H

#include "stm32f4xx.h"

/* ---- USART1 (Serial, PA9/PA10) ---- */
void DMA_USART1_TX_Init(void);
void DMA_USART1_Transmit(uint8_t *data, uint16_t len);
uint8_t DMA_USART1_IsTxBusy(void);

/* ---- USART2 (Bluetooth, PA2/PA3) ---- */
void DMA_USART2_TX_Init(void);
void DMA_USART2_Transmit(uint8_t *data, uint16_t len);
uint8_t DMA_USART2_IsTxBusy(void);

#endif
