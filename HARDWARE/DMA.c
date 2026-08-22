/**
 * @file    DMA.c
 * @brief   USART DMA transport for STM32F407.
 *
 * USART1: RX DMA2 Stream2 Channel4, TX DMA2 Stream7 Channel4.
 * USART2: RX DMA1 Stream5 Channel4, TX DMA1 Stream6 Channel4.
 *
 * TX uses normal mode because every queued message has an independent length.
 * RX uses circular mode. DMA half/full interrupts and USART IDLE interrupts
 * only wake CommTask; the task remains the sole RX consumer.
 */

#include "DMA.h"

#include <stddef.h>
#include <string.h>

#define DMA_TX_BUFFER_SIZE       256U
#define DMA_RX_HALF_SIZE         (DMA_UART_RX_BUFFER_SIZE / 2U)
#define DMA_IRQ_PRIORITY         6U
#define DMA_BLOCKING_TIMEOUT     0x00FFFFFFUL

/* DMA writes these buffers asynchronously, so CPU reads must stay observable. */
static volatile uint8_t s_usart1_rx_buffer[DMA_UART_RX_BUFFER_SIZE];
static volatile uint8_t s_usart2_rx_buffer[DMA_UART_RX_BUFFER_SIZE];
static uint8_t s_usart1_tx_buffer[DMA_TX_BUFFER_SIZE];
static uint8_t s_usart2_tx_buffer[DMA_TX_BUFFER_SIZE];

static volatile uint8_t s_usart1_tx_busy;
static volatile uint8_t s_usart2_tx_busy;
static volatile uint32_t s_usart1_tx_error_count;
static volatile uint32_t s_usart2_tx_error_count;
static volatile uint32_t s_usart1_rx_error_count;
static volatile uint32_t s_usart2_rx_error_count;
static volatile uint32_t s_usart1_completed_halves;
static volatile uint32_t s_usart2_completed_halves;

/* Read totals are owned exclusively by CommTask. */
static uint32_t s_usart1_read_total;
static uint32_t s_usart2_read_total;
static uint32_t s_usart1_rx_overflow_count;
static uint32_t s_usart2_rx_overflow_count;

static volatile TaskHandle_t s_comm_notify_task;

static void ConfigureDmaIrq(IRQn_Type irqn);
static void ConfigureTxDma(DMA_Stream_TypeDef *stream,
                           uint32_t channel,
                           uint32_t peripheral_address);
static void ConfigureRxDma(DMA_Stream_TypeDef *stream,
                           uint32_t channel,
                           uint32_t peripheral_address,
                           uint32_t memory_address);
static uint32_t GetRxWriteTotal(DMA_Stream_TypeDef *stream,
                                volatile uint32_t *completed_halves);
static uint16_t ReadCircularRx(volatile uint8_t *rx_buffer,
                               DMA_Stream_TypeDef *stream,
                               volatile uint32_t *completed_halves,
                               uint32_t *read_total,
                               uint32_t *overflow_count,
                               uint8_t *data,
                               uint16_t capacity);

void DMA_SetCommNotifyTask(TaskHandle_t task)
{
    s_comm_notify_task = task;
}

void DMA_NotifyCommTaskFromISR(void)
{
    BaseType_t higher_priority_task_woken = pdFALSE;
    TaskHandle_t notify_task = s_comm_notify_task;

    if (notify_task != NULL)
    {
        vTaskNotifyGiveFromISR(notify_task, &higher_priority_task_woken);
        portYIELD_FROM_ISR(higher_priority_task_woken);
    }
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

static void ConfigureTxDma(DMA_Stream_TypeDef *stream,
                           uint32_t channel,
                           uint32_t peripheral_address)
{
    DMA_InitTypeDef configuration;

    DMA_DeInit(stream);
    memset(&configuration, 0, sizeof(configuration));
    configuration.DMA_Channel = channel;
    configuration.DMA_PeripheralBaseAddr = peripheral_address;
    configuration.DMA_DIR = DMA_DIR_MemoryToPeripheral;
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

static void ConfigureRxDma(DMA_Stream_TypeDef *stream,
                           uint32_t channel,
                           uint32_t peripheral_address,
                           uint32_t memory_address)
{
    DMA_InitTypeDef configuration;

    DMA_DeInit(stream);
    memset(&configuration, 0, sizeof(configuration));
    configuration.DMA_Channel = channel;
    configuration.DMA_PeripheralBaseAddr = peripheral_address;
    configuration.DMA_Memory0BaseAddr = memory_address;
    configuration.DMA_DIR = DMA_DIR_PeripheralToMemory;
    configuration.DMA_BufferSize = DMA_UART_RX_BUFFER_SIZE;
    configuration.DMA_PeripheralInc = DMA_PeripheralInc_Disable;
    configuration.DMA_MemoryInc = DMA_MemoryInc_Enable;
    configuration.DMA_PeripheralDataSize = DMA_PeripheralDataSize_Byte;
    configuration.DMA_MemoryDataSize = DMA_MemoryDataSize_Byte;
    configuration.DMA_Mode = DMA_Mode_Circular;
    configuration.DMA_Priority = DMA_Priority_VeryHigh;
    configuration.DMA_FIFOMode = DMA_FIFOMode_Disable;
    configuration.DMA_FIFOThreshold = DMA_FIFOThreshold_1QuarterFull;
    configuration.DMA_MemoryBurst = DMA_MemoryBurst_Single;
    configuration.DMA_PeripheralBurst = DMA_PeripheralBurst_Single;
    DMA_Init(stream, &configuration);
    DMA_ITConfig(stream,
                 DMA_IT_HT | DMA_IT_TC | DMA_IT_TE | DMA_IT_DME | DMA_IT_FE,
                 ENABLE);
}

void DMA_USART1_Init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA2, ENABLE);
    ConfigureTxDma(DMA2_Stream7, DMA_Channel_4, (uint32_t)&USART1->DR);
    ConfigureRxDma(DMA2_Stream2, DMA_Channel_4, (uint32_t)&USART1->DR,
                   (uint32_t)s_usart1_rx_buffer);
    ConfigureDmaIrq(DMA2_Stream7_IRQn);
    ConfigureDmaIrq(DMA2_Stream2_IRQn);

    DMA_ClearFlag(DMA2_Stream2, DMA_FLAG_FEIF2 | DMA_FLAG_DMEIF2 |
                  DMA_FLAG_TEIF2 | DMA_FLAG_HTIF2 | DMA_FLAG_TCIF2);
    USART_DMACmd(USART1, USART_DMAReq_Tx | USART_DMAReq_Rx, ENABLE);
    DMA_Cmd(DMA2_Stream2, ENABLE);
}

void DMA_USART2_Init(void)
{
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_DMA1, ENABLE);
    ConfigureTxDma(DMA1_Stream6, DMA_Channel_4, (uint32_t)&USART2->DR);
    ConfigureRxDma(DMA1_Stream5, DMA_Channel_4, (uint32_t)&USART2->DR,
                   (uint32_t)s_usart2_rx_buffer);
    ConfigureDmaIrq(DMA1_Stream6_IRQn);
    ConfigureDmaIrq(DMA1_Stream5_IRQn);

    DMA_ClearFlag(DMA1_Stream5, DMA_FLAG_FEIF5 | DMA_FLAG_DMEIF5 |
                  DMA_FLAG_TEIF5 | DMA_FLAG_HTIF5 | DMA_FLAG_TCIF5);
    USART_DMACmd(USART2, USART_DMAReq_Tx | USART_DMAReq_Rx, ENABLE);
    DMA_Cmd(DMA1_Stream5, ENABLE);
}

uint8_t DMA_USART1_Transmit(const uint8_t *data, uint16_t length)
{
    if ((data == NULL) || (length == 0U) ||
        (length > DMA_TX_BUFFER_SIZE) || (s_usart1_tx_busy != 0U))
    {
        return 0U;
    }

    memcpy(s_usart1_tx_buffer, data, length);
    DMA_Cmd(DMA2_Stream7, DISABLE);
    DMA_ClearFlag(DMA2_Stream7, DMA_FLAG_FEIF7 | DMA_FLAG_DMEIF7 |
                  DMA_FLAG_TEIF7 | DMA_FLAG_HTIF7 | DMA_FLAG_TCIF7);
    DMA2_Stream7->M0AR = (uint32_t)s_usart1_tx_buffer;
    DMA2_Stream7->NDTR = length;
    s_usart1_tx_busy = 1U;
    DMA_Cmd(DMA2_Stream7, ENABLE);
    return 1U;
}

uint8_t DMA_USART2_Transmit(const uint8_t *data, uint16_t length)
{
    if ((data == NULL) || (length == 0U) ||
        (length > DMA_TX_BUFFER_SIZE) || (s_usart2_tx_busy != 0U))
    {
        return 0U;
    }

    memcpy(s_usart2_tx_buffer, data, length);
    DMA_Cmd(DMA1_Stream6, DISABLE);
    DMA_ClearFlag(DMA1_Stream6, DMA_FLAG_FEIF6 | DMA_FLAG_DMEIF6 |
                  DMA_FLAG_TEIF6 | DMA_FLAG_HTIF6 | DMA_FLAG_TCIF6);
    DMA1_Stream6->M0AR = (uint32_t)s_usart2_tx_buffer;
    DMA1_Stream6->NDTR = length;
    s_usart2_tx_busy = 1U;
    DMA_Cmd(DMA1_Stream6, ENABLE);
    return 1U;
}

void DMA_USART1_TransmitBlocking(const uint8_t *data, uint16_t length)
{
    uint32_t timeout = DMA_BLOCKING_TIMEOUT;

    if (DMA_USART1_Transmit(data, length) == 0U)
    {
        return;
    }
    while ((s_usart1_tx_busy != 0U) && (timeout > 0U))
    {
        timeout--;
        __NOP();
    }
    if (s_usart1_tx_busy != 0U)
    {
        DMA_Cmd(DMA2_Stream7, DISABLE);
        s_usart1_tx_busy = 0U;
        s_usart1_tx_error_count++;
    }
}

void DMA_USART2_TransmitBlocking(const uint8_t *data, uint16_t length)
{
    uint32_t timeout = DMA_BLOCKING_TIMEOUT;

    if (DMA_USART2_Transmit(data, length) == 0U)
    {
        return;
    }
    while ((s_usart2_tx_busy != 0U) && (timeout > 0U))
    {
        timeout--;
        __NOP();
    }
    if (s_usart2_tx_busy != 0U)
    {
        DMA_Cmd(DMA1_Stream6, DISABLE);
        s_usart2_tx_busy = 0U;
        s_usart2_tx_error_count++;
    }
}

uint8_t DMA_USART1_IsTxBusy(void)
{
    return s_usart1_tx_busy;
}

uint8_t DMA_USART2_IsTxBusy(void)
{
    return s_usart2_tx_busy;
}

static uint32_t GetRxWriteTotal(DMA_Stream_TypeDef *stream,
                                volatile uint32_t *completed_halves)
{
    uint32_t halves_before;
    uint32_t halves_after;
    uint32_t write_position;

    /* Repeat if an HT/TC interrupt changes the epoch during the snapshot. */
    do
    {
        halves_before = *completed_halves;
        write_position = DMA_UART_RX_BUFFER_SIZE - stream->NDTR;
        halves_after = *completed_halves;
    } while (halves_before != halves_after);

    return (halves_after * DMA_RX_HALF_SIZE) +
           (write_position % DMA_RX_HALF_SIZE);
}

static uint16_t ReadCircularRx(volatile uint8_t *rx_buffer,
                               DMA_Stream_TypeDef *stream,
                               volatile uint32_t *completed_halves,
                               uint32_t *read_total,
                               uint32_t *overflow_count,
                               uint8_t *data,
                               uint16_t capacity)
{
    uint32_t write_total;
    uint32_t available;
    uint16_t count;
    uint16_t index;

    if ((data == NULL) || (capacity == 0U))
    {
        return 0U;
    }

    write_total = GetRxWriteTotal(stream, completed_halves);
    available = write_total - *read_total;
    if (available > DMA_UART_RX_BUFFER_SIZE)
    {
        *overflow_count += available - DMA_UART_RX_BUFFER_SIZE;
        *read_total = write_total - DMA_UART_RX_BUFFER_SIZE;
        available = DMA_UART_RX_BUFFER_SIZE;
    }

    count = (available < capacity) ? (uint16_t)available : capacity;
    for (index = 0U; index < count; index++)
    {
        data[index] = rx_buffer[*read_total % DMA_UART_RX_BUFFER_SIZE];
        (*read_total)++;
    }
    return count;
}

uint16_t DMA_USART1_Read(uint8_t *data, uint16_t capacity)
{
    return ReadCircularRx(s_usart1_rx_buffer, DMA2_Stream2,
                          &s_usart1_completed_halves,
                          &s_usart1_read_total,
                          &s_usart1_rx_overflow_count,
                          data, capacity);
}

uint16_t DMA_USART2_Read(uint8_t *data, uint16_t capacity)
{
    return ReadCircularRx(s_usart2_rx_buffer, DMA1_Stream5,
                          &s_usart2_completed_halves,
                          &s_usart2_read_total,
                          &s_usart2_rx_overflow_count,
                          data, capacity);
}

uint32_t DMA_USART1_GetTxErrorCount(void)
{
    return s_usart1_tx_error_count;
}

uint32_t DMA_USART2_GetTxErrorCount(void)
{
    return s_usart2_tx_error_count;
}

uint32_t DMA_USART1_GetRxErrorCount(void)
{
    return s_usart1_rx_error_count;
}

uint32_t DMA_USART2_GetRxErrorCount(void)
{
    return s_usart2_rx_error_count;
}

uint32_t DMA_USART1_GetRxOverflowCount(void)
{
    return s_usart1_rx_overflow_count;
}

uint32_t DMA_USART2_GetRxOverflowCount(void)
{
    return s_usart2_rx_overflow_count;
}

void DMA2_Stream2_IRQHandler(void)
{
    uint8_t notify_task = 0U;

    if (DMA_GetITStatus(DMA2_Stream2, DMA_IT_HTIF2) != RESET)
    {
        DMA_ClearITPendingBit(DMA2_Stream2, DMA_IT_HTIF2);
        s_usart1_completed_halves++;
        notify_task = 1U;
    }
    if (DMA_GetITStatus(DMA2_Stream2, DMA_IT_TCIF2) != RESET)
    {
        DMA_ClearITPendingBit(DMA2_Stream2, DMA_IT_TCIF2);
        s_usart1_completed_halves++;
        notify_task = 1U;
    }
    if ((DMA_GetITStatus(DMA2_Stream2, DMA_IT_TEIF2) != RESET) ||
        (DMA_GetITStatus(DMA2_Stream2, DMA_IT_DMEIF2) != RESET) ||
        (DMA_GetITStatus(DMA2_Stream2, DMA_IT_FEIF2) != RESET))
    {
        DMA_ClearFlag(DMA2_Stream2, DMA_FLAG_FEIF2 | DMA_FLAG_DMEIF2 |
                      DMA_FLAG_TEIF2);
        s_usart1_rx_error_count++;
        if ((DMA2_Stream2->CR & DMA_SxCR_EN) == 0U)
        {
            DMA_Cmd(DMA2_Stream2, ENABLE);
        }
        notify_task = 1U;
    }
    if (notify_task != 0U)
    {
        DMA_NotifyCommTaskFromISR();
    }
}

void DMA1_Stream5_IRQHandler(void)
{
    uint8_t notify_task = 0U;

    if (DMA_GetITStatus(DMA1_Stream5, DMA_IT_HTIF5) != RESET)
    {
        DMA_ClearITPendingBit(DMA1_Stream5, DMA_IT_HTIF5);
        s_usart2_completed_halves++;
        notify_task = 1U;
    }
    if (DMA_GetITStatus(DMA1_Stream5, DMA_IT_TCIF5) != RESET)
    {
        DMA_ClearITPendingBit(DMA1_Stream5, DMA_IT_TCIF5);
        s_usart2_completed_halves++;
        notify_task = 1U;
    }
    if ((DMA_GetITStatus(DMA1_Stream5, DMA_IT_TEIF5) != RESET) ||
        (DMA_GetITStatus(DMA1_Stream5, DMA_IT_DMEIF5) != RESET) ||
        (DMA_GetITStatus(DMA1_Stream5, DMA_IT_FEIF5) != RESET))
    {
        DMA_ClearFlag(DMA1_Stream5, DMA_FLAG_FEIF5 | DMA_FLAG_DMEIF5 |
                      DMA_FLAG_TEIF5);
        s_usart2_rx_error_count++;
        if ((DMA1_Stream5->CR & DMA_SxCR_EN) == 0U)
        {
            DMA_Cmd(DMA1_Stream5, ENABLE);
        }
        notify_task = 1U;
    }
    if (notify_task != 0U)
    {
        DMA_NotifyCommTaskFromISR();
    }
}

void DMA2_Stream7_IRQHandler(void)
{
    uint8_t transfer_finished = 0U;

    if (DMA_GetITStatus(DMA2_Stream7, DMA_IT_TCIF7) != RESET)
    {
        DMA_ClearITPendingBit(DMA2_Stream7, DMA_IT_TCIF7);
        transfer_finished = 1U;
    }
    if ((DMA_GetITStatus(DMA2_Stream7, DMA_IT_TEIF7) != RESET) ||
        (DMA_GetITStatus(DMA2_Stream7, DMA_IT_DMEIF7) != RESET) ||
        (DMA_GetITStatus(DMA2_Stream7, DMA_IT_FEIF7) != RESET))
    {
        DMA_ClearFlag(DMA2_Stream7, DMA_FLAG_FEIF7 | DMA_FLAG_DMEIF7 |
                      DMA_FLAG_TEIF7);
        s_usart1_tx_error_count++;
        transfer_finished = 1U;
    }
    if (transfer_finished != 0U)
    {
        DMA_Cmd(DMA2_Stream7, DISABLE);
        s_usart1_tx_busy = 0U;
        DMA_NotifyCommTaskFromISR();
    }
}

void DMA1_Stream6_IRQHandler(void)
{
    uint8_t transfer_finished = 0U;

    if (DMA_GetITStatus(DMA1_Stream6, DMA_IT_TCIF6) != RESET)
    {
        DMA_ClearITPendingBit(DMA1_Stream6, DMA_IT_TCIF6);
        transfer_finished = 1U;
    }
    if ((DMA_GetITStatus(DMA1_Stream6, DMA_IT_TEIF6) != RESET) ||
        (DMA_GetITStatus(DMA1_Stream6, DMA_IT_DMEIF6) != RESET) ||
        (DMA_GetITStatus(DMA1_Stream6, DMA_IT_FEIF6) != RESET))
    {
        DMA_ClearFlag(DMA1_Stream6, DMA_FLAG_FEIF6 | DMA_FLAG_DMEIF6 |
                      DMA_FLAG_TEIF6);
        s_usart2_tx_error_count++;
        transfer_finished = 1U;
    }
    if (transfer_finished != 0U)
    {
        DMA_Cmd(DMA1_Stream6, DISABLE);
        s_usart2_tx_busy = 0U;
        DMA_NotifyCommTaskFromISR();
    }
}
