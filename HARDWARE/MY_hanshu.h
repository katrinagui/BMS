#ifndef __MY_hanshu_H
#define __MY_hanshu_H

#include <stdint.h>   // 确保 uint8_t 类型可用

// 异常检测与保护函数，异常时自动关闭对应MOS管
uint8_t OV_State_Function(uint8_t *OV_Flag);
uint8_t UV_State_Function(uint8_t *UV_Flag);
uint8_t OT_State_Function(uint8_t *OT_Flag);
uint8_t UT_State_Function(uint8_t *UT_Flag);

// 充电状态检测函数，设置充电标志位
uint8_t CHG_State_Function(uint8_t *CHG_Flag, float *CC_A);

// 异常恢复检测函数，清除标志位后恢复MOS管
uint8_t OV_State_Check_Function(uint8_t *OV_Flag);
uint8_t UV_State_Check_Function(uint8_t *UV_Flag);
uint8_t OT_State_Check_Function(uint8_t *OT_Flag);
uint8_t UT_State_Check_Function(uint8_t *UT_Flag);
uint8_t CHG_State_Clear_Function(uint8_t *CHG_Flag, float *CC_A);

// 组合标志状态函数，根据各标志位组合控制MOS管开关
uint8_t Flag_State_Function(uint8_t *OV_Flag, uint8_t *UV_Flag, uint8_t *OT_Flag, uint8_t *UT_Flag ,float *CC_A ) ;

// 均衡电压控制函数（用于充电时均衡电压差过大）
uint8_t VD_Open_Function(uint8_t enable);
void Manual_Intervention(const char* reason);
uint8_t Disable_FETs(void);
uint8_t Enable_FETs(void);

// 均衡状态全局变量（供串口监控）
extern uint8_t g_balance_cell;  // 当前均衡电芯索引 0-4, 0xFF=无均衡
extern float g_balance_time;    // 当前均衡持续时间（秒）

// 以下函数在源文件中未定义，可能需要补充实现
// uint8_t ODC_State_Function(uint8_t *ODC_Flag);
// uint8_t OCC_State_Function(uint8_t *OCC_Flag);
// uint8_t UT_OT_State_Clear_Function(void);

#endif /* __MY_hanshu_H */

