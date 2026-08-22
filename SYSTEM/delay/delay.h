/**
 * @file    delay.h
 * @brief   FreeRTOS-aware delay interface using the Cortex-M4 DWT counter.
 */
#ifndef BMS_DELAY_H
#define BMS_DELAY_H

#include <stdint.h>

void delay_init(uint8_t system_clock_mhz);
void delay_ms(uint16_t milliseconds);
void delay_us(uint32_t microseconds);

/* Compatibility aliases used by the software-I2C and AFE drivers. */
#define Delay_us delay_us
#define Delay_ms delay_ms

#endif /* BMS_DELAY_H */
