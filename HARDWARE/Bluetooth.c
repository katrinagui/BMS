/**
 * @file    Bluetooth.c
 * @brief   USART2 Bluetooth driver (PA2 TX, PA3 RX, 115200 8N1).
 *
 * TX uses a static FreeRTOS queue and normal DMA. RX uses circular DMA with
 * IDLE/HT/TC wake-ups; CommTask is the only consumer of received bytes.
 */

#include "Bluetooth.h"

#include "DMA.h"
#include "FreeRTOS.h"
#include "queue.h"
#include "task.h"

#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>

#define BLUETOOTH_IRQ_PRIORITY       6U
#define BLUETOOTH_TX_QUEUE_LENGTH    8U
#define BLUETOOTH_TX_MESSAGE_SIZE    256U

typedef struct
{
    uint16_t length;
    uint8_t data[BLUETOOTH_TX_MESSAGE_SIZE];
} BluetoothTxMessage;

static QueueHandle_t s_tx_queue;
static StaticQueue_t s_tx_queue_control;
static uint8_t s_tx_queue_storage[BLUETOOTH_TX_QUEUE_LENGTH *
                                  sizeof(BluetoothTxMessage)];
static volatile uint32_t s_uart_rx_error_count;
static volatile uint32_t s_tx_drop_count;

static void IncrementTxDropCount(void);

void Bluetooth_Init(void)
{
    GPIO_InitTypeDef gpio;
    USART_InitTypeDef usart;
    NVIC_InitTypeDef nvic;

    s_tx_queue = xQueueCreateStatic(BLUETOOTH_TX_QUEUE_LENGTH,
                                    sizeof(BluetoothTxMessage),
                                    s_tx_queue_storage,
                                    &s_tx_queue_control);
    configASSERT(s_tx_queue != NULL);

    RCC_APB1PeriphClockCmd(RCC_APB1Periph_USART2, ENABLE);
    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOA, ENABLE);

    gpio.GPIO_Mode = GPIO_Mode_AF;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_50MHz;

    gpio.GPIO_Pin = GPIO_Pin_2;
    GPIO_Init(GPIOA, &gpio);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource2, GPIO_AF_USART2);

    gpio.GPIO_Pin = GPIO_Pin_3;
    GPIO_Init(GPIOA, &gpio);
    GPIO_PinAFConfig(GPIOA, GPIO_PinSource3, GPIO_AF_USART2);

    usart.USART_BaudRate = 115200U;
    usart.USART_HardwareFlowControl = USART_HardwareFlowControl_None;
    usart.USART_Mode = USART_Mode_Tx | USART_Mode_Rx;
    usart.USART_Parity = USART_Parity_No;
    usart.USART_StopBits = USART_StopBits_1;
    usart.USART_WordLength = USART_WordLength_8b;
    USART_Init(USART2, &usart);

    USART_ITConfig(USART2, USART_IT_IDLE, ENABLE);
    USART_ITConfig(USART2, USART_IT_ERR, ENABLE);

    nvic.NVIC_IRQChannel = USART2_IRQn;
    nvic.NVIC_IRQChannelCmd = ENABLE;
    nvic.NVIC_IRQChannelPreemptionPriority = BLUETOOTH_IRQ_PRIORITY;
    nvic.NVIC_IRQChannelSubPriority = 0U;
    NVIC_Init(&nvic);

    USART_Cmd(USART2, ENABLE);
    DMA_USART2_Init();
}

void Bluetooth_SendArray(const uint8_t *data, uint16_t length)
{
    BluetoothTxMessage message;

    if ((data == NULL) || (length == 0U))
    {
        return;
    }
    if (length > BLUETOOTH_TX_MESSAGE_SIZE)
    {
        length = BLUETOOTH_TX_MESSAGE_SIZE;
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
        DMA_USART2_TransmitBlocking(message.data, message.length);
    }
}

void Bluetooth_SendString(const char *string)
{
    size_t length;

    if (string == NULL)
    {
        return;
    }

    length = strlen(string);
    if (length > BLUETOOTH_TX_MESSAGE_SIZE)
    {
        length = BLUETOOTH_TX_MESSAGE_SIZE;
    }
    Bluetooth_SendArray((const uint8_t *)string, (uint16_t)length);
}

void Bluetooth_Printf(const char *format, ...)
{
    char text[BLUETOOTH_TX_MESSAGE_SIZE];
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
    Bluetooth_SendArray((const uint8_t *)text,
                        (uint16_t)formatted_length);
}

void Bluetooth_ProcessTx(void)
{
    BluetoothTxMessage message;

    if ((s_tx_queue != NULL) && (DMA_USART2_IsTxBusy() == 0U) &&
        (xQueueReceive(s_tx_queue, &message, 0U) == pdPASS))
    {
        if (DMA_USART2_Transmit(message.data, message.length) == 0U)
        {
            IncrementTxDropCount();
        }
    }
}

uint16_t Bluetooth_Read(uint8_t *data, uint16_t capacity)
{
    return DMA_USART2_Read(data, capacity);
}

uint32_t Bluetooth_GetRxOverflowCount(void)
{
    return DMA_USART2_GetRxOverflowCount();
}

uint32_t Bluetooth_GetRxErrorCount(void)
{
    return s_uart_rx_error_count + DMA_USART2_GetRxErrorCount();
}

uint32_t Bluetooth_GetTxDropCount(void)
{
    return s_tx_drop_count;
}

static void IncrementTxDropCount(void)
{
    taskENTER_CRITICAL();
    s_tx_drop_count++;
    taskEXIT_CRITICAL();
}

void USART2_IRQHandler(void)
{
    uint32_t status = USART2->SR;
    uint32_t error_mask = USART_SR_ORE | USART_SR_NE |
                          USART_SR_FE | USART_SR_PE;

    if ((status & (USART_SR_IDLE | error_mask)) == 0U)
    {
        return;
    }

    (void)USART2->DR;
    if ((status & error_mask) != 0U)
    {
        s_uart_rx_error_count++;
    }
    DMA_NotifyCommTaskFromISR();
}
