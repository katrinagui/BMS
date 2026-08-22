/**
 * @file    led.c
 * @brief   Active-low status LED driver for PB10..PB15.
 */

#include "led.h"

#include "stm32f4xx_gpio.h"
#include "stm32f4xx_rcc.h"

#define LED1_PIN       GPIO_Pin_15
#define LED2_PIN       GPIO_Pin_14
#define LED3_PIN       GPIO_Pin_13
#define LED4_PIN       GPIO_Pin_12
#define LED5_PIN       GPIO_Pin_11
#define LED6_PIN       GPIO_Pin_10
#define ALL_LED_PINS   (LED1_PIN | LED2_PIN | LED3_PIN | LED4_PIN | \
                        LED5_PIN | LED6_PIN)

static void LedOn(uint16_t pin);
static void LedOff(uint16_t pin);

void LED_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    /* Set the inactive level before enabling outputs to avoid a flash. */
    GPIO_SetBits(GPIOB, ALL_LED_PINS);

    gpio.GPIO_Pin = ALL_LED_PINS;
    gpio.GPIO_Mode = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_PP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    GPIO_Init(GPIOB, &gpio);
}

static void LedOn(uint16_t pin)
{
    /* GPIO BSRR writes are atomic and safe against unrelated GPIO updates. */
    GPIO_ResetBits(GPIOB, pin);
}

static void LedOff(uint16_t pin)
{
    GPIO_SetBits(GPIOB, pin);
}

void LED1_ON(void)
{
    LedOn(LED1_PIN);
}

void LED1_OFF(void)
{
    LedOff(LED1_PIN);
}

void LED2_ON(void)
{
    LedOn(LED2_PIN);
}

void LED2_OFF(void)
{
    LedOff(LED2_PIN);
}

void LED3_ON(void)
{
    LedOn(LED3_PIN);
}

void LED3_OFF(void)
{
    LedOff(LED3_PIN);
}

void LED4_ON(void)
{
    LedOn(LED4_PIN);
}

void LED4_OFF(void)
{
    LedOff(LED4_PIN);
}

void LED5_ON(void)
{
    LedOn(LED5_PIN);
}

void LED5_OFF(void)
{
    LedOff(LED5_PIN);
}

void LED6_ON(void)
{
    LedOn(LED6_PIN);
}

void LED6_OFF(void)
{
    LedOff(LED6_PIN);
}
