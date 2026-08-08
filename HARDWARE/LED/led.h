#ifndef __LED_H
#define __LED_H
#include "sys.h"

void LED_Init(void);

#define LED1 PBout(15)
#define LED2 PBout(14)
#define LED3 PBout(13)
#define LED4 PBout(12)
#define LED5 PBout(11)
#define LED6 PBout(10)

void LED1_ON(void); void LED1_OFF(void);
void LED2_ON(void); void LED2_OFF(void);
void LED3_ON(void); void LED3_OFF(void);
void LED4_ON(void); void LED4_OFF(void);
void LED5_ON(void); void LED5_OFF(void);
void LED6_ON(void); void LED6_OFF(void);
#endif
