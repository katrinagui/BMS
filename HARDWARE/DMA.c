/**
 * @file    DMA.c
 * @brief   Blocking DMA for USART1/USART2 TX (STM32F407)
 * @note    USART1_TX: DMA2 Stream 7, Channel 4
 *          USART2_TX: DMA1 Stream 6, Channel 4 (RM0090 Table 42)
 *          Per STM32F407 RM0090 DMA request mapping tables.
 *
 *          Each Transmit() call:
 *          1. Waits for USART TC (previous frame fully on the wire)
 *          2. Copies data to internal buffer
 *          3. Configures and starts DMA (Normal mode)
 *          4. Polls DMA TCIF with timeout
 *          5. Polls USART TC (last byte shifted out)
 */
#include "DMA.h"
#include <string.h>

#define TX_BUF_SIZE  256

/* ==================================================================
 *  USART1  (DMA2 Stream 7, Channel 4)
 * ================================================================ */

static uint8_t tx1_buf[TX_BUF_SIZE];

void DMA_USART1_TX_Init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA2, ENABLE);

    DMA_DeInit(DMA2_Stream7);

    DMA_InitTypeDef d = {0};
    d.DMA_Channel            = DMA_Channel_4;
    d.DMA_PeripheralBaseAddr = (uint32_t)&USART1->DR;
    d.DMA_Memory0BaseAddr    = (uint32_t)0;
    d.DMA_DIR                = DMA_DIR_MemoryToPeripheral;
    d.DMA_BufferSize         = 0;
    d.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
    d.DMA_MemoryInc          = DMA_MemoryInc_Enable;
    d.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    d.DMA_MemoryDataSize     = DMA_MemoryDataSize_Byte;
    d.DMA_Mode               = DMA_Mode_Normal;
    d.DMA_Priority           = DMA_Priority_High;
    d.DMA_FIFOMode           = DMA_FIFOMode_Disable;
    d.DMA_FIFOThreshold      = DMA_FIFOThreshold_1QuarterFull;
    d.DMA_MemoryBurst        = DMA_MemoryBurst_Single;
    d.DMA_PeripheralBurst    = DMA_PeripheralBurst_Single;
    DMA_Init(DMA2_Stream7, &d);

    USART_DMACmd(USART1, USART_DMAReq_Tx, ENABLE);
}

void DMA_USART1_Transmit(uint8_t *data, uint16_t len)
{
    if (len == 0) return;
    if (len > TX_BUF_SIZE) len = TX_BUF_SIZE;

    /* 1. Wait for previous activity to fully finish */
    while (DMA_GetCmdStatus(DMA2_Stream7) == ENABLE);
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET);

    /* 2. Copy to internal buffer so caller stack can unwind */
    memcpy(tx1_buf, data, len);

    /* 3. Disable stream, then configure transfer */
    DMA_Cmd(DMA2_Stream7, DISABLE);
    while (DMA_GetCmdStatus(DMA2_Stream7) == ENABLE);

    DMA2_Stream7->NDTR = len;
    DMA2_Stream7->M0AR = (uint32_t)tx1_buf;

    DMA_ClearFlag(DMA2_Stream7, DMA_FLAG_TCIF7);

    /* 4. Enable stream — TXE=1 immediately triggers first transfer */
    DMA_Cmd(DMA2_Stream7, ENABLE);

    /* 5. Poll TCIF7 with timeout */
    uint32_t timeout = 0xFFFFFF;
    while (DMA_GetFlagStatus(DMA2_Stream7, DMA_FLAG_TCIF7) == RESET) {
        if (--timeout == 0) {
            DMA_Cmd(DMA2_Stream7, DISABLE);
            return;
        }
    }

    /* 6. Wait for last byte to actually reach the wire */
    while (USART_GetFlagStatus(USART1, USART_FLAG_TC) == RESET);

    DMA_Cmd(DMA2_Stream7, DISABLE);
}

uint8_t DMA_USART1_IsTxBusy(void)
{
    return (DMA_GetCmdStatus(DMA2_Stream7) == ENABLE) ? 1 : 0;
}

/* ==================================================================
 *  USART2  (DMA1 Stream 6, Channel 4)
 *  RM0090 Table 42: Stream 5=USART2_RX, Stream 6=USART2_TX
 * ================================================================ */

static uint8_t tx2_buf[TX_BUF_SIZE];

void DMA_USART2_TX_Init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA1, ENABLE);

    DMA_DeInit(DMA1_Stream6);

    DMA_InitTypeDef d = {0};
    d.DMA_Channel            = DMA_Channel_4;
    d.DMA_PeripheralBaseAddr = (uint32_t)&USART2->DR;
    d.DMA_Memory0BaseAddr    = (uint32_t)0;
    d.DMA_DIR                = DMA_DIR_MemoryToPeripheral;
    d.DMA_BufferSize         = 0;
    d.DMA_PeripheralInc      = DMA_PeripheralInc_Disable;
    d.DMA_MemoryInc          = DMA_MemoryInc_Enable;
    d.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    d.DMA_MemoryDataSize     = DMA_MemoryDataSize_Byte;
    d.DMA_Mode               = DMA_Mode_Normal;
    d.DMA_Priority           = DMA_Priority_High;
    d.DMA_FIFOMode           = DMA_FIFOMode_Disable;
    d.DMA_FIFOThreshold      = DMA_FIFOThreshold_1QuarterFull;
    d.DMA_MemoryBurst        = DMA_MemoryBurst_Single;
    d.DMA_PeripheralBurst    = DMA_PeripheralBurst_Single;
    DMA_Init(DMA1_Stream6, &d);

    USART_DMACmd(USART2, USART_DMAReq_Tx, ENABLE);
}

void DMA_USART2_Transmit(uint8_t *data, uint16_t len)
{
    if (len == 0) return;
    if (len > TX_BUF_SIZE) len = TX_BUF_SIZE;

    while (DMA_GetCmdStatus(DMA1_Stream6) == ENABLE);
    while (USART_GetFlagStatus(USART2, USART_FLAG_TC) == RESET);

    memcpy(tx2_buf, data, len);

    DMA_Cmd(DMA1_Stream6, DISABLE);
    while (DMA_GetCmdStatus(DMA1_Stream6) == ENABLE);

    DMA1_Stream6->NDTR = len;
    DMA1_Stream6->M0AR = (uint32_t)tx2_buf;

    DMA_ClearFlag(DMA1_Stream6, DMA_FLAG_TCIF6);

    DMA_Cmd(DMA1_Stream6, ENABLE);

    uint32_t timeout = 0xFFFFFF;
    while (DMA_GetFlagStatus(DMA1_Stream6, DMA_FLAG_TCIF6) == RESET) {
        if (--timeout == 0) {
            DMA_Cmd(DMA1_Stream6, DISABLE);
            return;
        }
    }

    while (USART_GetFlagStatus(USART2, USART_FLAG_TC) == RESET);

    DMA_Cmd(DMA1_Stream6, DISABLE);
}

uint8_t DMA_USART2_IsTxBusy(void)
{
    return (DMA_GetCmdStatus(DMA1_Stream6) == ENABLE) ? 1 : 0;
}
