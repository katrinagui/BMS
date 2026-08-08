/**
 * @file    Bluetooth.c
 * @brief   USART2 driver for Bluetooth module (PA2/TX, PA3/RX)
 * @chip    STM32F407VET6
 * @note    115200bps, configured for the connected Bluetooth module.
 *          USART2 is on APB1 (not APB2 like USART1).
 *          TX uses non-blocking DMA (DMA1 Stream 3 Ch4 → ring buffer).
 *          Bluetooth_SendByte uses polling AFTER DMA idle, so polling
 *          and DMA never race on USART2->DR.
 */
#include "stm32f4xx.h"
#include "Bluetooth.h"
#include "DMA.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

#define BLUETOOTH_RX_BUFFER_SIZE  128U
#define BLUETOOTH_TX_QUEUE_LENGTH 8U
#define BLUETOOTH_TX_MESSAGE_SIZE 256U

typedef struct
{
    char data[BLUETOOTH_TX_MESSAGE_SIZE];
} BluetoothTxMessage;

static volatile uint16_t s_rx_head;
static volatile uint16_t s_rx_tail;
static uint8_t s_rx_buffer[BLUETOOTH_RX_BUFFER_SIZE];
static volatile uint32_t s_rx_overflow_count;
static volatile uint32_t s_tx_drop_count;

static QueueHandle_t s_tx_queue;
static StaticQueue_t s_tx_queue_control;
static uint8_t s_tx_queue_storage[BLUETOOTH_TX_QUEUE_LENGTH *
                                  sizeof(BluetoothTxMessage)];

void Bluetooth_Init(void)
{
    s_tx_queue = xQueueCreateStatic(BLUETOOTH_TX_QUEUE_LENGTH,
                                    sizeof(BluetoothTxMessage),
                                    s_tx_queue_storage,
                                    &s_tx_queue_control);
    configASSERT(s_tx_queue != NULL);

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);

    GPIO_InitTypeDef GPIO_InitStructure;

    /* PA2 — USART2_TX, AF7 */
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_AF;
    GPIO_InitStructure.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStructure.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_2;
    GPIO_Init(GPIOA, &GPIO_InitStructure);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource2, GPIO_AF_USART2);

    /* PA3 — USART2_RX, AF7 */
    GPIO_InitStructure.GPIO_Mode  = GPIO_Mode_AF;
    GPIO_InitStructure.GPIO_OType = GPIO_OType_PP;
    GPIO_InitStructure.GPIO_PuPd  = GPIO_PuPd_UP;
    GPIO_InitStructure.GPIO_Speed = GPIO_Speed_50MHz;
    GPIO_InitStructure.GPIO_Pin   = GPIO_Pin_3;
    GPIO_Init(GPIOA, &GPIO_InitStructure);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource3, GPIO_AF_USART2);

    USART_InitTypeDef USART_InitStructure;
    USART_InitStructure.USART_BaudRate            = 115200;
    USART_InitStructure.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    USART_InitStructure.USART_Mode                = USART_Mode_Tx | USART_Mode_Rx;
    USART_InitStructure.USART_Parity              = USART_Parity_No;
    USART_InitStructure.USART_StopBits            = USART_StopBits_1;
    USART_InitStructure.USART_WordLength          = USART_WordLength_8b;
    USART_Init(USART2, &USART_InitStructure);

    USART_ITConfig(USART2, USART_IT_RXNE, ENABLE);

    NVIC_InitTypeDef NVIC_InitStructure;
    NVIC_InitStructure.NVIC_IRQChannel                   = USART2_IRQn;
    NVIC_InitStructure.NVIC_IRQChannelCmd                = ENABLE;
    NVIC_InitStructure.NVIC_IRQChannelPreemptionPriority = 6;
    NVIC_InitStructure.NVIC_IRQChannelSubPriority        = 0;
    NVIC_Init(&NVIC_InitStructure);

    /* USART must be enabled BEFORE USART_DMACmd sets DMAT.
       DMAT needs UE=1 to latch TXE-to-DMA request correctly. */
    USART_Cmd(USART2, ENABLE);
    DMA_USART2_TX_Init();
}

void Bluetooth_SendByte(uint8_t Byte)
{
    Bluetooth_SendArray(&Byte, 1U);
}

void Bluetooth_SendArray(uint8_t *Array, uint16_t Length)
{
    BluetoothTxMessage message;

    if ((Array == NULL) || (Length == 0U))
    {
        return;
    }

    if (Length >= BLUETOOTH_TX_MESSAGE_SIZE)
    {
        Length = BLUETOOTH_TX_MESSAGE_SIZE - 1U;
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
        DMA_USART2_TransmitBlocking((uint8_t *)message.data, Length);
    }
}

void Bluetooth_SendString(char *String)
{
    DMA_USART2_Transmit((uint8_t *)String, strlen(String));
}

static uint32_t _Bt_Pow(uint32_t X, uint32_t Y)
{
    uint32_t Result = 1;
    while (Y--) Result *= X;
    return Result;
}

void Bluetooth_SendNumber(uint32_t Number, uint8_t Length)
{
    uint8_t i;
    for (i = 0; i < Length; i++) {
        Bluetooth_SendByte(Number / _Bt_Pow(10, Length - i - 1) % 10 + '0');
    }
}

void Bluetooth_Printf(char *format, ...)
{
    char String[256];
    va_list arg;
    va_start(arg, format);
    vsnprintf(String, sizeof(String), format, arg);
    va_end(arg);
    Bluetooth_SendString(String);
}

void Bluetooth_ProcessTx(void)
{
    BluetoothTxMessage message;

    if ((s_tx_queue != NULL) && (DMA_USART2_IsTxBusy() == 0U) &&
        (xQueueReceive(s_tx_queue, &message, 0U) == pdPASS))
    {
        if (DMA_USART2_Transmit((uint8_t *)message.data,
                                (uint16_t)strlen(message.data)) == 0U)
        {
            s_tx_drop_count++;
        }
    }
}

void USART2_IRQHandler(void)
{
    if (USART_GetITStatus(USART2, USART_IT_RXNE) == SET) {
        uint16_t next_head;
        uint8_t byte = (uint8_t)USART_ReceiveData(USART2);

        next_head = (uint16_t)((s_rx_head + 1U) % BLUETOOTH_RX_BUFFER_SIZE);
        if (next_head != s_rx_tail)
        {
            s_rx_buffer[s_rx_head] = byte;
            s_rx_head = next_head;
        }
        else
        {
            s_rx_overflow_count++;
        }
        USART_ClearITPendingBit(USART2, USART_IT_RXNE);
    }
}

uint8_t Bluetooth_GetRxFlag(void)
{
    return (s_rx_head != s_rx_tail) ? 1U : 0U;
}

uint8_t Bluetooth_GetRxData(void)
{
    uint8_t byte = 0U;

    if (s_rx_head != s_rx_tail)
    {
        byte = s_rx_buffer[s_rx_tail];
        s_rx_tail = (uint16_t)((s_rx_tail + 1U) %
                              BLUETOOTH_RX_BUFFER_SIZE);
    }

    return byte;
}

uint32_t Bluetooth_GetRxOverflowCount(void)
{
    return s_rx_overflow_count;
}

uint32_t Bluetooth_GetTxDropCount(void)
{
    return s_tx_drop_count;
}
