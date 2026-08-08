#ifndef __DELAY_H
#define __DELAY_H 			   
#include "sys.h"	          // sys.h 中已包含 stm32f4xx.h 等必要头文件

//////////////////////////////////////////////////////////////////////////////////  
// STM32F407开发板
// 使用SysTick的普通计数模式对延迟进行管理(支持ucosii)
// 包括 delay_us, delay_ms
////////////////////////////////////////////////////////////////////////////////// 	 

void delay_init(u8 SYSCLK);
void delay_ms(u16 nms);
void delay_us(u32 nus);

// 为兼容软件I2C等模块中调用的 Delay_us / Delay_ms（大写D），增加宏映射
#define Delay_us delay_us
#define Delay_ms delay_ms

#endif

