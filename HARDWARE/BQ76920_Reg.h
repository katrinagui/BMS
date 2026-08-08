#ifndef __BQ76920_REG_H
#define __BQ76920_REG_H

#include "stm32f4xx.h"                  // Device header
//#include "stm32f10x.h"

// BQ76920 7-bit I2C address (固定为 0x08)
#define BQ76920_ADDRESS          0x08

// 寄存器地址定义
#define BQ76920_SYS_STAT         0x00   // 系统状态寄存器
#define BQ76920_CELLBAL1         0x01   // 电池均衡控制1 (电池1~5)
#define BQ76920_SYS_CTRL1        0x04   // 系统控制1
#define BQ76920_SYS_CTRL2        0x05   // 系统控制2
#define BQ76920_PROTECT1         0x06   // 保护设置1
#define BQ76920_PROTECT2         0x07   // 保护设置2
#define BQ76920_PROTECT3         0x08   // 保护设置3
#define BQ76920_OV_TRIP          0x09   // 过压保护阈值
#define BQ76920_UV_TRIP          0x0A   // 欠压保护阈值
#define BQ76920_CC_CFG           0x0B   // 库仑计数器配置
#define BQ76920_VC1_HI           0x0C   // 电池1电压高8位
#define BQ76920_VC1_LO           0x0D   // 电池1电压低8位
#define BQ76920_VC2_HI           0x0E   // 电池2电压高8位
#define BQ76920_VC2_LO           0x0F   // 电池2电压低8位
#define BQ76920_VC3_HI           0x10   // 电池3电压高8位
#define BQ76920_VC3_LO           0x11   // 电池3电压低8位
#define BQ76920_VC4_HI           0x12   // 电池4电压高8位
#define BQ76920_VC4_LO           0x13   // 电池4电压低8位
#define BQ76920_VC5_HI           0x14   // 电池5电压高8位
#define BQ76920_VC5_LO           0x15   // 电池5电压低8位
#define BQ76920_BAT_HI           0x2A   // 总电压高8位
#define BQ76920_BAT_LO           0x2B   // 总电压低8位
#define BQ76920_TS1_HI           0x2C   // 热敏电阻1或内部温度高8位
#define BQ76920_TS1_LO           0x2D   // 热敏电阻1或内部温度低8位
#define BQ76920_CC_HI            0x32   // 库仑计数器高8位
#define BQ76920_CC_LO            0x33   // 库仑计数器低8位
#define BQ76920_ADCGAIN1         0x50   // ADC增益高2位
#define BQ76920_ADCOFFSET        0x51   // ADC偏移量
#define BQ76920_ADCGAIN2         0x59   // ADC增益低3位

uint8_t CRC8(uint8_t *ptr, uint8_t len, uint8_t key);


#endif
