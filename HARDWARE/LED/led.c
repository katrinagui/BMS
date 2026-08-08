/**
 * @file    led.c
 * @brief   6-LED indicator driver (PB10~PB15)
 * @chip    STM32F407VET6
 * @note    Active-low, bit-band via PBout(), U13~U18
 */
#include "led.h"

void LED_Init(void){
 GPIO_InitTypeDef G;
 RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB,ENABLE);
 G.GPIO_Pin=GPIO_Pin_15|GPIO_Pin_14|GPIO_Pin_13|GPIO_Pin_12|GPIO_Pin_11|GPIO_Pin_10;
 G.GPIO_Mode=GPIO_Mode_OUT; G.GPIO_OType=GPIO_OType_PP; G.GPIO_Speed=GPIO_Speed_100MHz; G.GPIO_PuPd=GPIO_PuPd_UP;
 GPIO_Init(GPIOB,&G);
 GPIO_SetBits(GPIOB,GPIO_Pin_15|GPIO_Pin_14|GPIO_Pin_13|GPIO_Pin_12|GPIO_Pin_11|GPIO_Pin_10);
}
void LED1_ON(void){LED1=0;} void LED1_OFF(void){LED1=1;}
void LED2_ON(void){LED2=0;} void LED2_OFF(void){LED2=1;}
void LED3_ON(void){LED3=0;} void LED3_OFF(void){LED3=1;}
void LED4_ON(void){LED4=0;} void LED4_OFF(void){LED4=1;}
void LED5_ON(void){LED5=0;} void LED5_OFF(void){LED5=1;}
void LED6_ON(void){LED6=0;} void LED6_OFF(void){LED6=1;}
