/**
 * @file    stm32f4xx_it.c
 * @brief   Cortex-M4 exception handlers with debugger-visible fault capture.
 *
 * SVC, PendSV and SysTick are deliberately absent: the FreeRTOS ARM_CM4F
 * port owns those vectors. Peripheral handlers live with their drivers.
 */

#include "stm32f4xx_it.h"

#include "stm32f4xx.h"

volatile uint32_t g_fault_exception;
volatile uint32_t g_fault_cfsr;
volatile uint32_t g_fault_hfsr;
volatile uint32_t g_fault_mmfar;
volatile uint32_t g_fault_bfar;

static void FaultTrap(BmsExceptionType exception)
{
    g_fault_exception = (uint32_t)exception;
    g_fault_cfsr = SCB->CFSR;
    g_fault_hfsr = SCB->HFSR;
    g_fault_mmfar = SCB->MMFAR;
    g_fault_bfar = SCB->BFAR;
    __DSB();

    for (;;)
    {
        /* Do not feed IWDG; registers remain inspectable until reset. */
    }
}

void NMI_Handler(void)
{
    FaultTrap(BMS_EXCEPTION_NMI);
}

void HardFault_Handler(void)
{
    FaultTrap(BMS_EXCEPTION_HARDFAULT);
}

void MemManage_Handler(void)
{
    FaultTrap(BMS_EXCEPTION_MEMMANAGE);
}

void BusFault_Handler(void)
{
    FaultTrap(BMS_EXCEPTION_BUSFAULT);
}

void UsageFault_Handler(void)
{
    FaultTrap(BMS_EXCEPTION_USAGEFAULT);
}

void DebugMon_Handler(void)
{
    /* Debug monitor events are handled by the connected debugger. */
}
