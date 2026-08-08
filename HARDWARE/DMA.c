/**
 * @file    DMA.c
 * @brief   Interrupt-driven USART1/USART2 TX DMA for STM32F407.
 *
 * USART1 uses DMA2 Stream7 Channel4. USART2 uses DMA1 Stream6 Channel4.
 * The communication task is notified from each DMA completion/error ISR.
 */

#include "DMA.h"

#include <string.h>

#define TX_BUFFER_SIZE              256U
#define DMA_IRQ_PRIORITY            6U
#define DMA_BLOCKING_TIMEOUT        0x00FFFFFFUL

static uint8_t s_tx1_buffer[TX_BUFFER_SIZE];
static uint8_t s_tx2_buffer[TX_BUFFER_SIZE];
static volatile uint8_t s_tx1_busy;
static volatile uint8_t s_tx2_busy;
static volatile uint32_t s_tx1_error_count;
static volatile uint32_t s_tx2_error_count;
static TaskHandle_t s_tx_notify_task;

static void ConfigureTxDma(DMA_Stream_TypeDef *stream,
                           uint32_t channel,
                           uint32_t peripheral_address);
static void ConfigureDmaIrq(IRQn_Type irqn);
static void NotifyTxTaskFromIsr(void);

void DMA_SetTxNotifyTask(TaskHandle_t task)
{
    s_tx_notify_task = task;
}

static void ConfigureTxDma(DMA_Stream_TypeDef *stream,
                           uint32_t channel,
                           uint32_t peripheral_address)
{
    DMA_InitTypeDef configuration;

    DMA_DeInit(stream);
    memset(&configuration, 0, sizeof(configuration));
    configuration.DMA_Channel = channel;
    configuration.DMA_PeripheralBaseAddr = peripheral_address;
    configuration.DMA_Memory0BaseAddr = 0U;
    configuration.DMA_DIR = DMA_DIR_MemoryToPeripheral;
    configuration.DMA_BufferSize = 0U;
    configuration.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    configuration.DMA_MemoryInc = DMA_MemoryInc_Enable;
    configuration.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    configuration.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;
    configuration.DMA_Mode = DMA_Mode_Normal;
    configuration.DMA_Priority = DMA_Priority_High;
    configuration.DMA_FIFOMode = DMA_FIFOMode_Disable;
    configuration.DMA_FIFOThreshold = DMA_FIFOThreshold_1QuarterFull;
    configuration.DMA_MemoryBurst = DMA_MemoryBurst_Single;
    configuration.DMA_PeripheralBurst = DMA_PeripheralBurst_Single;
    DMA_Init(stream, &configuration);
    DMA_ITConfig(stream, DMA_IT_TC | DMA_IT_TE | DMA_IT_DME | DMA_IT_FE,
                 ENABLE);
}

static void ConfigureDmaIrq(IRQn_Type irqn)
{
    NVIC_InitTypeDef configuration;

    configuration.NVIC_IRQChannel = irqn;
    configuration.NVIC_IRQChannelPreemptionPriority = DMA_IRQ_PRIORITY;
    configuration.NVIC_IRQChannelSubPriority = 0U;
    configuration.NVIC_IRQChannelCmd = ENABLE;
    NVIC_Init(&configuration);
}

void DMA_USART1_TX_Init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA2, ENABLE);
    ConfigureTxDma(DMA2_Stream7, DMA_Channel_4, (uint32_t)&USART1->DR);
    ConfigureDmaIrq(DMA2_Stream7_IRQn);
    USART_DMACmd(USART1, USART_DMAReq_Tx, ENABLE);
}

uint8_t DMA_USART1_Transmit(uint8_t *data, uint16_t length)
{
    if ((data == NULL) || (length == 0U) || (length > TX_BUFFER_SIZE) ||
        (s_tx1_busy != 0U))
    {
        return 0U;
    }

    memcpy(s_tx1_buffer, data, length);
    DMA_Cmd(DMA2_Stream7, DISABLE);
    DMA_ClearFlag(DMA2_Stream7, DMA_FLAG_FEIF7 | DMA_FLAG_DMEIF7 |
                  DMA_FLAG_TEIF7 | DMA_FLAG_HTIF7 | DMA_FLAG_TCIF7);
    DMA2_Stream7->NDTR = length;
    DMA2_Stream7->M0AR = (uint32_t)s_tx1_buffer;
    s_tx1_busy = 1U;
    DMA_Cmd(DMA2_Stream7, ENABLE);
    return 1U;
}

void DMA_USART1_TransmitBlocking(uint8_t *data, uint16_t length)
{
    uint32_t timeout = DMA_BLOCKING_TIMEOUT;

    if (DMA_USART1_Transmit(data, length) == 0U)
    {
        return;
    }

    while ((s_tx1_busy != 0U) && (timeout-- > 0U))
    {
        __NOP();
    }

    if (s_tx1_busy != 0U)
    {
        DMA_Cmd(DMA2_Stream7, DISABLE);
        s_tx1_busy = 0U;
        s_tx1_error_count++;
    }
}

uint8_t DMA_USART1_IsTxBusy(void)
{
    return s_tx1_busy;
}

uint32_t DMA_USART1_GetErrorCount(void)
{
    return s_tx1_error_count;
}

void DMA_USART2_TX_Init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA1, ENABLE);
    ConfigureTxDma(DMA1_Stream6, DMA_Channel_4, (uint32_t)&USART2->DR);
    ConfigureDmaIrq(DMA1_Stream6_IRQn);
    USART_DMACmd(USART2, USART_DMAReq_Tx, ENABLE);
}

uint8_t DMA_USART2_Transmit(uint8_t *data, uint16_t length)
{
    if ((data == NULL) || (length == 0U) || (length > TX_BUFFER_SIZE) ||
        (s_tx2_busy != 0U))
    {
        return 0U;
    }

    memcpy(s_tx2_buffer, data, length);
    DMA_Cmd(DMA1_Stream6, DISABLE);
    DMA_ClearFlag(DMA1_Stream6, DMA_FLAG_FEIF6 | DMA_FLAG_DMEIF6 |
                  DMA_FLAG_TEIF6 | DMA_FLAG_HTIF6 | DMA_FLAG_TCIF6);
    DMA1_Stream6->NDTR = length;
    DMA1_Stream6->M0AR = (uint32_t)s_tx2_buffer;
    s_tx2_busy = 1U;
    DMA_Cmd(DMA1_Stream6, ENABLE);
    return 1U;
}

void DMA_USART2_TransmitBlocking(uint8_t *data, uint16_t length)
{
    uint32_t timeout = DMA_BLOCKING_TIMEOUT;

    if (DMA_USART2_Transmit(data, length) == 0U)
    {
        return;
    }

    while ((s_tx2_busy != 0U) && (timeout-- > 0U))
    {
        __NOP();
    }

    if (s_tx2_busy != 0U)
    {
        DMA_Cmd(DMA1_Stream6, DISABLE);
        s_tx2_busy = 0U;
        s_tx2_error_count++;
    }
}

uint8_t DMA_USART2_IsTxBusy(void)
{
    return s_tx2_busy;
}

uint32_t DMA_USART2_GetErrorCount(void)
{
    return s_tx2_error_count;
}

static void NotifyTxTaskFromIsr(void)
{
    BaseType_t higher_priority_task_woken = pdFALSE;

    if (s_tx_notify_task != NULL)
    {
        vTaskNotifyGiveFromISR(s_tx_notify_task, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
}

void DMA2_Stream7_IRQHandler(void)
{
    if (DMA_GetITStatus(DMA2_Stream7, DMA_IT_TCIF7) != RESET)
    {
        DMA_ClearITPendingBit(DMA2_Stream7, DMA_IT_TCIF7);
    }
    else if ((DMA_GetITStatus(DMA2_Stream7, DMA_IT_TEIF7) != RESET) ||
             (DMA_GetITStatus(DMA2_Stream7, DMA_IT_DMEIF7) != RESET) ||
             (DMA_GetITStatus(DMA2_Stream7, DMA_IT_FEIF7) != RESET))
    {
        DMA_ClearFlag(DMA2_Stream7, DMA_FLAG_FEIF7 | DMA_FLAG_DMEIF7 |
                      DMA_FLAG_TEIF7 | DMA_FLAG_HTIF7 | DMA_FLAG_TCIF7);
        s_tx1_error_count++;
    }
    else
    {
        return;
    }

    DMA_Cmd(DMA2_Stream7, DISABLE);
    s_tx1_busy = 0U;
    NotifyTxTaskFromIsr();
}

void DMA1_Stream6_IRQHandler(void)
{
    if (DMA_GetITStatus(DMA1_Stream6, DMA_IT_TCIF6) != RESET)
    {
        DMA_ClearITPendingBit(DMA1_Stream6, DMA_IT_TCIF6);
    }
    else if ((DMA_GetITStatus(DMA1_Stream6, DMA_IT_TEIF6) != RESET) ||
             (DMA_GetITStatus(DMA1_Stream6, DMA_IT_DMEIF6) != RESET) ||
             (DMA_GetITStatus(DMA1_Stream6, DMA_IT_FEIF6) != RESET))
    {
        DMA_ClearFlag(DMA1_Stream6, DMA_FLAG_FEIF6 | DMA_FLAG_DMEIF6 |
                      DMA_FLAG_TEIF6 | DMA_FLAG_HTIF6 | DMA_FLAG_TCIF6);
        s_tx2_error_count++;
    }
    else
    {
        return;
    }

    DMA_Cmd(DMA1_Stream6, DISABLE);
    s_tx2_busy = 0U;
    NotifyTxTaskFromIsr();
}
