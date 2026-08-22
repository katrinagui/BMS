/**
 * @file    stm32f4xx_it.h
 * @brief   Cortex-M4 exception handler declarations.
 */
#ifndef BMS_STM32F4XX_IT_H
#define BMS_STM32F4XX_IT_H

#include <stdint.h>

typedef enum
{
    BMS_EXCEPTION_NONE = 0,
    BMS_EXCEPTION_NMI,
    BMS_EXCEPTION_HARDFAULT,
    BMS_EXCEPTION_MEMMANAGE,
    BMS_EXCEPTION_BUSFAULT,
    BMS_EXCEPTION_USAGEFAULT
} BmsExceptionType;

extern volatile uint32_t g_fault_exception;
extern volatile uint32_t g_fault_cfsr;
extern volatile uint32_t g_fault_hfsr;
extern volatile uint32_t g_fault_mmfar;
extern volatile uint32_t g_fault_bfar;

void NMI_Handler(void);
void HardFault_Handler(void);
void MemManage_Handler(void);
void BusFault_Handler(void);
void UsageFault_Handler(void);
void DebugMon_Handler(void);

#endif /* BMS_STM32F4XX_IT_H */
