/**
 * @file    Serial.c
 * @brief   USART1 debug driver (PA9 TX, PA10 RX, 115200 8N1).
 *
 * TX messages are copied into a static FreeRTOS queue and sent with normal
 * DMA. RX runs continuously in circular DMA mode; USART IDLE only wakes the
 * communication task and never performs protocol parsing in the ISR.
 */

#include "Serial.h"

#include "DMA.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define SERIAL_IRQ_PRIORITY       6U
#define SERIAL_TX_QUEUE_LENGTH    8U
#define SERIAL_TX_MESSAGE_SIZE    256U

typedef struct
{
    uint16_t length;
    uint8_t data[SERIAL_TX_MESSAGE_SIZE];
} SerialTxMessage;

static QueueHandle_t s_tx_queue;
static StaticQueue_t s_tx_queue_control;
static uint8_t s_tx_queue_storage[SERIAL_TX_QUEUE_LENGTH *
                                  sizeof(SerialTxMessage)];
static volatile uint32_t s_uart_rx_error_count;
static volatile uint32_t s_tx_drop_count;

static void IncrementTxDropCount(void);

void Serial_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef nvic;

    s_tx_queue = xQueueCreateStatic(SERIAL_TX_QUEUE_LENGTH,
                                    sizeof(SerialTxMessage),
                                    s_tx_queue_storage,
                                    &s_tx_queue_control);
    configASSERT(s_tx_queue != NULL);

    RCC_APB2PeriphClockCmd(RCC_APB2Periph_USART1, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);

    gpio.GPIO_Mode = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = GPIO_Pin_9;
    GPIO_Init(GPIOA, &gpio);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource9, GPIO_AF_USART1);

    gpio.GPIO_Pin = GPIO_Pin_10;
    GPIO_Init(GPIOA, &gpio);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource10, GPIO_AF_USART1);

    usart.USART_BaudRate = 115200U;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_WordLength = USART_WordLength_8b;
    USART_Init(USART1, &usart);

    /* IDLE handles short bursts; DMA HT/TC handles uninterrupted streams. */
    USART_ITConfig(USART1, USART_IT_IDLE, ENABLE);
    USART_ITConfig(USART1, USART_IT_ERR, ENABLE);

    nvic.NVIC_IRQChannel = USART1_IRQn;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    nvic.NVIC_IRQChannelPreemptionPriority = SERIAL_IRQ_PRIORITY;
    nvic.NVIC_IRQChannelSubPriority = 0U;
    NVIC_Init(&nvic);

    USART_Cmd(USART1, ENABLE);
    DMA_USART1_Init();
}

void Serial_SendArray(const uint8_t *data, uint16_t length)
{
    SerialTxMessage message;

    if ((data == NULL) || (length == 0U))
    {
        return;
    }
    if (length > SERIAL_TX_MESSAGE_SIZE)
    {
        length = SERIAL_TX_MESSAGE_SIZE;
    }

    message.length = length;
    memcpy(message.data, data, length);

    if (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING)
    {
        if (xQueueSend(s_tx_queue, &message, 0U) != pdPASS)
        {
            IncrementTxDropCount();
        }
    }
    else
    {
        DMA_USART1_TransmitBlocking(message.data, message.length);
    }
}

void Serial_SendString(const char *string)
{
    size_t length;

    if (string == NULL)
    {
        return;
    }

    length = strlen(string);
    if (length > SERIAL_TX_MESSAGE_SIZE)
    {
        length = SERIAL_TX_MESSAGE_SIZE;
    }
    Serial_SendArray((const uint8_t *)string, (uint16_t)length);
}

void Serial_Printf(const char *format, ...)
{
    char text[SERIAL_TX_MESSAGE_SIZE];
    va_list arguments;
    int formatted_length;

    if (format == NULL)
    {
        return;
    }

    va_start(arguments, format);
    formatted_length = vsnprintf(text, sizeof(text), format, arguments);
    va_end(arguments);

    if (formatted_length <= 0)
    {
        return;
    }
    if (formatted_length >= (int)sizeof(text))
    {
        formatted_length = (int)sizeof(text) - 1;
    }
    Serial_SendArray((const uint8_t *)text, (uint16_t)formatted_length);
}

int fputc(int character, FILE *stream)
{
    uint8_t byte = (uint8_t)character;

    (void)stream;
    Serial_SendArray(&byte, 1U);
    return character;
}

void Serial_ProcessTx(void)
{
    SerialTxMessage message;

    if ((s_tx_queue != NULL) && (DMA_USART1_IsTxBusy() == 0U) &&
        (xQueueReceive(s_tx_queue, &message, 0U) == pdPASS))
    {
        if (DMA_USART1_Transmit(message.data, message.length) == 0U)
        {
            IncrementTxDropCount();
        }
    }
}

uint16_t Serial_Read(uint8_t *data, uint16_t capacity)
{
    return DMA_USART1_Read(data, capacity);
}

uint32_t Serial_GetRxOverflowCount(void)
{
    return DMA_USART1_GetRxOverflowCount();
}

uint32_t Serial_GetRxErrorCount(void)
{
    return s_uart_rx_error_count + DMA_USART1_GetRxErrorCount();
}

uint32_t Serial_GetTxDropCount(void)
{
    return s_tx_drop_count;
}

static void IncrementTxDropCount(void)
{
    taskENTER_CRITICAL();
    s_tx_drop_count++;
    taskEXIT_CRITICAL();
}

void USART1_IRQHandler(void)
{
    uint32_t status = USART1->SR;
    uint32_t error_mask = USART_SR_ORE | USART_SR_NE |
                          USART_SR_FE | USART_SR_PE;

    if ((status & (USART_SR_IDLE | error_mask)) == 0U)
    {
        return;
    }

    /* STM32F4 clears IDLE and RX error flags by reading SR, then DR. */
    (void)USART1->DR;
    if ((status & error_mask) != 0U)
    {
        s_uart_rx_error_count++;
    }
    DMA_NotifyCommTaskFromISR();
}
