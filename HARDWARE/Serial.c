/**
 * @file    Serial.c
 * @brief   USART1 driver (PA9/TX, PA10/RX)
 * @chip    STM32F407VET6
 * @note    115200bps, interrupt RX, printf redirect (fputc).
 *          TX uses non-blocking DMA (DMA2 Stream 7 Ch4 → ring buffer).
 *          Serial_SendByte uses polling AFTER waiting for DMA idle,
 *          so polling and DMA never touch USART1->DR concurrently.
 */
#include "stm32f4xx.h"
#include "Serial.h"
#include "DMA.h"
#include "Delay.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define SERIAL_RX_BUFFER_SIZE  128U
#define SERIAL_TX_QUEUE_LENGTH 8U
#define SERIAL_TX_MESSAGE_SIZE 256U

typedef struct
{
    char data[SERIAL_TX_MESSAGE_SIZE];
} SerialTxMessage;

static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;
static uint8_t s_rx_buffer[SERIAL_RX_BUFFER_SIZE];
static volatile uint32_t s_rx_overflow_count;
static volatile uint32_t s_tx_drop_count;

static QueueHandle_t s_tx_queue;
static StaticQueue_t s_tx_queue_control;
static uint8_t s_tx_queue_storage[SERIAL_TX_QUEUE_LENGTH * sizeof(SerialTxMessage)];

void Serial_Init(void)
{
    s_tx_queue = xQueueCreateStatic(SERIAL_TX_QUEUE_LENGTH,
                                    sizeof(SerialTxMessage),
                                    s_tx_queue_storage,
                                    &s_tx_queue_control);
    configASSERT(s_tx_queue != NULL);

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);

    GPIO_InitTypeDef GPIO_InitStructure;

    /* PA9 — USART1_TX, AF7, push-pull */
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_AF;
    GPIO_InitStructure.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStructure.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_9;
    GPIO_Init(GPIOA, &GPIO_InitStructure);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource9, GPIO_AF_USART1);

    /* PA10 — USART1_RX, AF7 */
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_AF;
    GPIO_InitStructure.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStructure.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_10;
    GPIO_Init(GPIOA, &GPIO_InitStructure);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource10, GPIO_AF_USART1);

    USART_InitTypeDef USART_InitStructure;
    USART_InitStructure.USART_BaudRate            = 115200;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_InitStructure.USART_Parity              = USART_Parity_No;
    USART_InitStructure.USART_StopBits            = USART_StopBits_1;
    USART_InitStructure.USART_WordLength          = USART_WordLength_8b;
    USART_Init(USART1, &USART_InitStructure);

    USART_ITConfig(USART1, USART_IT_RXNE, ENABLE);

    NVIC_InitTypeDef NVIC_InitStructure;
    NVIC_InitStructure.NVIC_IRQChannel                   = USART1_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 6;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority        = 0;
    NVIC_Init(&NVIC_InitStructure);

    /* USART must be enabled BEFORE USART_DMACmd sets DMAT.
       DMAT needs UE=1 to latch TXE-to-DMA request correctly. */
    USART_Cmd(USART1, ENABLE);
    DMA_USART1_TX_Init();
}

void Serial_SendByte(uint8_t Byte)
{
    Serial_SendArray(&Byte, 1U);
}

void Serial_SendArray(uint8_t *Array, uint16_t Length)
{
    SerialTxMessage message;

    if ((Array == NULL) || (Length == 0U))
    {
        return;
    }

    if (Length >= SERIAL_TX_MESSAGE_SIZE)
    {
        Length = SERIAL_TX_MESSAGE_SIZE - 1U;
    }

    memcpy(message.data, Array, Length);
    message.data[Length] = '\0';

    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
    {
        if (xQueueSend(s_tx_queue, &message, 0U) != pdPASS)
        {
            s_tx_drop_count++;
        }
    }
    else
    {
        DMA_USART1_TransmitBlocking((uint8_t *)message.data, Length);
    }
}

void Serial_SendString(char *String)
{
    DMA_USART1_Transmit((uint8_t *)String, strlen(String));
}

uint32_t Serial_Pow(uint32_t X, uint32_t Y)
{
    uint32_t Result = 1;
    while (Y--) Result *= X;
    return Result;
}

void Serial_SendNumber(uint32_t Number, uint8_t Length)
{
    uint8_t i;
    for (i = 0; i < Length; i++) {
        Serial_SendByte(Number / Serial_Pow(10, Length - i - 1) % 10 + '0');
    }
}

int fputc(int ch, FILE *f)
{
    uint8_t byte = (uint8_t)ch;

    (void)f;
    Serial_SendArray(&byte, 1U);
    return ch;
}

void Serial_Printf(char *format, ...)
{
    char String[256];
    va_list arg;
    va_start(arg, format);
    vsnprintf(String, sizeof(String), format, arg);
    va_end(arg);
    Serial_SendString(String);
}

void Serial_ProcessTx(void)
{
    SerialTxMessage message;

    if ((s_tx_queue != NULL) && (DMA_USART1_IsTxBusy() == 0U) &&
        (xQueueReceive(s_tx_queue, &message, 0U) == pdPASS))
    {
        if (DMA_USART1_Transmit((uint8_t *)message.data,
                                (uint16_t)strlen(message.data)) == 0U)
        {
            s_tx_drop_count++;
        }
    }
}

void USART1_IRQHandler(void)
{
    if (USART_GetITStatus(USART1, USART_IT_RXNE) == SET) {
        uint16_t next_head;
        uint8_t byte = (uint8_t)USART_ReceiveData(USART1);

        next_head = (uint16_t)((s_rx_head + 1U) % SERIAL_RX_BUFFER_SIZE);
        if (next_head != s_rx_tail)
        {
            s_rx_buffer[s_rx_head] = byte;
            s_rx_head = next_head;
        }
        else
        {
            s_rx_overflow_count++;
        }
        USART_ClearITPendingBit(USART1, USART_IT_RXNE);
    }
}

uint8_t Serial_GetRxFlag(void)
{
    return (s_rx_head != s_rx_tail) ? 1U : 0U;
}

uint8_t Serial_GetRxData(void)
{
    uint8_t byte = 0U;

    if (s_rx_head != s_rx_tail)
    {
        byte = s_rx_buffer[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1U) % SERIAL_RX_BUFFER_SIZE);
    }

    return byte;
}

uint32_t Serial_GetRxOverflowCount(void)
{
    return s_rx_overflow_count;
}

uint32_t Serial_GetTxDropCount(void)
{
    return s_tx_drop_count;
}
