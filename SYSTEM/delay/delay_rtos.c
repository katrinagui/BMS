/**
 * @file    delay_rtos.c
 * @brief   FreeRTOS-compatible delay implementation for STM32F407.
 *
 * SysTick belongs exclusively to FreeRTOS. Microsecond delays use the DWT
 * cycle counter. Millisecond delays block the current task after the scheduler
 * starts and use DWT busy-waiting during early hardware initialisation.
 */

#include "delay.h"

#include "FreeRTOS.h"
#include "task.h"

#include "stm32f4xx.h"

static uint32_t s_cycles_per_us;

void delay_init(uint8_t sysclk_mhz)
{
    s_cycles_per_us = (uint32_t)sysclk_mhz;

    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0U;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
}

void delay_us(uint32_t microseconds)
{
    uint32_t start;
    uint32_t cycles;

    if ((microseconds == 0U) || (s_cycles_per_us == 0U))
    {
        return;
    }

    start = DWT->CYCCNT;
    cycles = microseconds * s_cycles_per_us;

    while ((uint32_t)(DWT->CYCCNT - start) < cycles)
    {
        __NOP();
    }
}

void delay_ms(uint16_t milliseconds)
{
    if (milliseconds == 0U)
    {
        return;
    }

    if ((__get_IPSR() == 0U) &&
        (xTaskGetSchedulerState() == taskSCHEDULER_RUNNING))
    {
        TickType_t ticks = pdMS_TO_TICKS(milliseconds);

        if (ticks == 0U)
        {
            ticks = 1U;
        }

        vTaskDelay(ticks);
        return;
    }

    while (milliseconds > 0U)
    {
        delay_us(1000U);
        milliseconds--;
    }
}
