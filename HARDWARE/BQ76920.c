/**
 * @file    BQ76920.c
 * @brief   BQ76920 AFE driver (I2C + CRC, voltage/temperature/current/balancing/FET)
 * @chip    BQ76920 (TI)
 * @note    I2C addr 0x08, CRC-8 poly 0x07, 5-cell config
 */
#/**
 * @file    BQ76920.c
 * @brief   BQ76920 AFE driver (I2C+CRC, voltage/temp/current/balancing/FET)
 * @chip    BQ76920 (TI)
 * @note    I2C addr 0x08, CRC-8 poly 0x07, 5-cell config
 */
#include "sys.h"
#include "BQ76920_Reg.h"
#include "MyI2C.h"
#include "Serial.h"
#include "Delay.h"
#include "math.h" 
// 用于温度计算中的 logf

#define BQ76920_ADDRESS   0x08

uint8_t sys_stat = 0 ;

//固定校验值
int GAIN = 378;          // uV/LSB  (voltage ADC)
int ADC_offset = 44;      // mV
float g_cc_lsb_uv = 8.44f; // uV/LSB (CC counter, updated by GetOffset from factory cal)

/**
  * @file    BQ76920.c
  * 参    数：RegAddress 寄存器地址，范围：参考MPU6050手册的寄存器描述
  * 参    数：Data 要写入寄存器的数据，范围：0x00~0xFF
  * @note    I2C addr 0x08, CRC-8 poly 0x07, 5-cell config
  */
uint8_t CRC8(uint8_t *ptr, uint8_t len, uint8_t key)
{
    uint8_t crc = 0;
    uint8_t i;
    while (len--)
    {
        crc ^= *ptr++;
        for (i = 0; i < 8; i++)
        {
            if (crc & 0x80)
                crc = (crc << 1) ^ key;
            else
                crc <<= 1;
        }
    }
    return crc;
}

// 写寄存器（带 CRC，返回 1=成功，0=失败）
uint8_t BQ76920_WriteReg(uint8_t RegAddress, uint8_t Data)
{
    uint8_t retry = 3;
    uint8_t ack;
    while (retry--)
    {
        MyI2C_Start();

        // 发送从机地址 + 写
        MyI2C_SendByte(BQ76920_ADDRESS << 1);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        // 发送寄存器地址
        MyI2C_SendByte(RegAddress);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        // 发送数据
        MyI2C_SendByte(Data);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        // 计算 CRC
        uint8_t crc_data[3] = {
            BQ76920_ADDRESS << 1,
            RegAddress,
            Data
        };
        uint8_t crc = CRC8(crc_data, 3, 0x07);

        // 发送 CRC
        MyI2C_SendByte(crc);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        MyI2C_Stop();
        return 1; // 成功
    }
    return 0; // 失败
}

// 读寄存器（带 CRC，数据通过指针返回，返回 1=成功，0=失败）
uint8_t BQ76920_ReadReg(uint8_t RegAddress, uint8_t *pData)
{
    uint8_t retry = 3;
    uint8_t ack;
    while (retry--)
    {
        // 写部分：发送从机地址和寄存器地址
        MyI2C_Start();
        MyI2C_SendByte(BQ76920_ADDRESS << 1);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        MyI2C_SendByte(RegAddress);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        // 重启
        MyI2C_Start();
        MyI2C_SendByte((BQ76920_ADDRESS << 1) | 1);
        ack = MyI2C_ReceiveAck();
        if (ack) { MyI2C_Stop(); continue; }

        // 接收数据
        uint8_t data = MyI2C_ReceiveByte();
        MyI2C_SendAck(0); // 发送 ACK，准备接收 CRC

        // 接收 CRC
        uint8_t received_crc = MyI2C_ReceiveByte();
        MyI2C_SendAck(1); // 閸欐垿鈧?NAK閿涘瞼绮ㄩ弶?

        MyI2C_Stop();

        // 计算预期 CRC（基于读地址和数据）
        uint8_t crc_data[2] = {
            (BQ76920_ADDRESS << 1) | 1,
            data
        };
        uint8_t expected_crc = CRC8(crc_data, 2, 0x07);

        if (received_crc == expected_crc)
        {
            *pData = data;
            return 1; // 成功
        }
        // CRC 错误，重试
    }
    return 0; // 失败
}
/**
  * @brief  Read factory calibration from BQ76920 (ADCGAIN1/2, ADCOFFSET)
  *         Updates global GAIN (uV/LSB) and ADC_offset (mV).
  *         Based on bms_demo Get_offset() logic.
  */
void BQ76920_GetOffset(void)
{
    uint8_t gain1 = 0, gain2 = 0, adc_gain;
    uint8_t ok = 0;

    if (BQ76920_ReadReg(BQ76920_ADCGAIN1, &gain1)) ok++;
    if (BQ76920_ReadReg(BQ76920_ADCGAIN2, &gain2)) ok++;

    if (ok == 2) {
        adc_gain = ((gain1 & 0x0C) << 1) + ((gain2 & 0xE0) >> 5);
        GAIN     = 365 + adc_gain;           // uV/LSB

        /* Extract 5-bit CC gain from ADCGAIN registers */
        /* ADCGAIN1[3:2]=CC_GAIN[1:0], ADCGAIN2[7:5]=CC_GAIN[4:2] */
        uint8_t cc_gain = ((gain1 >> 2) & 0x03) | ((gain2 & 0xE0) >> 3);
        /* CC_LSB = 8.44 * (1 + (cc_gain - 16) * 0.005), centered at nominal 16 */
        g_cc_lsb_uv = 8.44f * (1.0f + (int8_t)(cc_gain - 16) * 0.005f);
    }
    /* else: keep previous GAIN (default 378) and g_cc_lsb_uv (default 8.44) */

    if (BQ76920_ReadReg(BQ76920_ADCOFFSET, &gain2)) {
        ADC_offset = gain2;                  // mV (raw, per demo)
    }
    /* else: keep previous ADC_offset (default 44) */
}





//芯片初始化
//如果该函数运行成功且CRC校验都通过的话，该函数整体返回0，并且转递过来的指针会变成0xff
//如果CRC校验不通过的话，函数整体会返回1，并且传递过来的指针会变成CRC校验错误的寄存器的地址

uint8_t BQ76920_Init(uint8_t *reg_error)
{
    uint8_t reg_val;
    uint8_t status;
		//MyI2C_Init();
		BQ76920_GetOffset();
    // -------------------- 第 1 步：清除初始状态标志 --------------------
    // 读取 SYS_STAT 寄存器，查看上电后是否存在硬件故障标志
    status = BQ76920_ReadReg(BQ76920_SYS_STAT, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_SYS_STAT;
		return 1 ; 
		}	
    //Serial_Printf("Initial SYS_STAT: 0x%02X\r\n", reg_val);

    // 写 1 清除所有状态位（特性：写 1 清除对应位，前提是故障源已消失）
    status = BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFF);
    if (status == 0) {
		*reg_error = BQ76920_SYS_STAT;
		return 1 ; 
		}	
    // 再次读取确认清除结果（此时应只有 CC_READY 位可能因 ADC 未开启而为 0）
    status = BQ76920_ReadReg(BQ76920_SYS_STAT, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_SYS_STAT;
		return 1 ; 
		}	
    //Serial_Printf("SYS_STAT Ready: 0x%02X\r\n", reg_val);

    // -------------------- 第 2 步：配置保护参数 --------------------
    // PROTECT1 寄存器 (0x06)：配置短路保护 (SCD)
    // 	 0x8C = 10001100
    //   bit7 (RSNS)   = 1   -> 高量程（适用于较大检流电阻）
    //   bit6-5 (RSVD) = 00
    //   bit4-3 (SCD_DELAY) = 01 -> 短路延迟 100 µs (00:50µs, 01:100µs, 10:200µs, 11:400µs)
    //   bit2-0 (SCD_THRESH) = 100 -> 阈值档位 4（与 RSNS=1 配合，短路阈值约为 132.8mV）
    status = BQ76920_WriteReg(BQ76920_PROTECT1, 0x8C);
    if (status == 0) {
		*reg_error = BQ76920_PROTECT1;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_PROTECT1, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_PROTECT1;
		return 1 ; 
		}
    //Serial_Printf("PROTECT1 = 0x%02X\r\n", reg_val);

    // PROTECT2 寄存器 (0x07)：配置放电过流保护 (OCD)
    // 	 0x0B = 00001011
    //   bit7-5 (RSVD) = 000 保留位 
    //   bit6-4 (OCD_D) = 000 -> 过流延迟档位 2（典型延迟值需参考手册，如 20ms ）
    //   bit3-0 (OCD_T) = 1011  -> 阈值档位 3（与 RSNS=1 配合，过流阈值约为 44.5mV）
    status = BQ76920_WriteReg(BQ76920_PROTECT2, 0x0B);
    if (status == 0) {
		*reg_error = BQ76920_PROTECT2;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_PROTECT2, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_PROTECT2;
		return 1 ; 
		}
    //Serial_Printf("PROTECT2 = 0x%02X\r\n", reg_val);

    // PROTECT3 寄存器 (0x08)：配置过压/欠压延迟
    //   0x50 = 01010000
    //   bit7-6 (UV_DELAY) = 01 -> 欠压延迟 4 秒 (00:1s, 01:4s, 10:8s, 11:16s)
    //   bit5-4 (OV_DELAY) = 01 -> 过压延迟 2 秒 (00:1s, 01:2s, 10:4s, 11:8s)
    //   bit3-0 (RSVD)     = 0000
    status = BQ76920_WriteReg(BQ76920_PROTECT3, 0x50);
    if (status == 0) {
		*reg_error = BQ76920_PROTECT3;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_PROTECT3, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_PROTECT3;
		return 1 ; 
		}
    //Serial_Printf("PROTECT3 = 0x%02X\r\n", reg_val);

    // OV_TRIP 寄存器 (0x09)：设置过压阈值 (14位ADC码的中间8位)
    // 0xAE = 10101110，构成完整阈值 = 10 10101110 1000 (0xAE8)
    // 根据增益/偏移计算，此值对应约 4.20V 的过压保护点（用户根据电池规格调整）
    status = BQ76920_WriteReg(BQ76920_OV_TRIP, 0xAF);
    if (status == 0) {
		*reg_error = BQ76920_OV_TRIP;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_OV_TRIP, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_OV_TRIP;
		return 1 ; 
		}
    //Serial_Printf("OV_TRIP = 0x%02X\r\n", reg_val);

    // UV_TRIP 寄存器 (0x0A)：设置欠压阈值 (14位ADC码的中间8位)
    // 0xB8 = 10111000，构成完整阈值 = 01 10111000 0000 (0xB80)
    // 根据增益/偏移计算，此值对应约 2.7V 的欠压保护点（用户根据电池规格调整）
		// 0x96 = 10010110 约等于 2.5V欠压数值
    status = BQ76920_WriteReg(BQ76920_UV_TRIP, 0x96);
    if (status == 0) {
		*reg_error = BQ76920_UV_TRIP;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_UV_TRIP, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_UV_TRIP;
		return 1 ; 
		}
    //Serial_Printf("UV_TRIP = 0x%02X\r\n", reg_val);

    // -------------------- 第 3 步：配置库仑计数器 CC_CFG --------------------
    // CC_CFG 寄存器 (0x0B)：数据手册强制要求写入 0x19 以保证库仑计数器性能
    status = BQ76920_WriteReg(BQ76920_CC_CFG, 0x19);
    if (status == 0) {
		*reg_error = BQ76920_CC_CFG;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_CC_CFG, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_CC_CFG;
		return 1 ; 
		}
    //Serial_Printf("CC_CFG = 0x%02X\r\n", reg_val);

    // -------------------- 第 4 步：配置 SYS_CTRL1（启动 ADC 和温度测量） --------------------
    // SYS_CTRL1 寄存器 (0x04)
    // 写入 0x18 = 00011000
    //   bit4 (ADC_EN)    = 1   -> 开启 ADC，OV/UV 保护生效
    //   bit3 (TEMP_SEL)  = 1   -> 选择外部热敏电阻 (TS1) 作为温度源
    //   bit2 (RSVD)      = 0   -> 必须为 0
    //   bit1-0 (SHUT_A/B)= 00  -> 确保不进入 SHIP 模式
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL1, (1<<4) | (1<<3));
    if (status == 0) {
		*reg_error = BQ76920_SYS_CTRL1;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL1, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_SYS_CTRL1;
		return 1 ; 
		}
    //Serial_Printf("SYS_CTRL1 = 0x%02X\r\n", reg_val);

    // 等待 ADC 稳定（典型 250ms 周期）
    Delay_ms(300);

    // -------------------- 第 5 步：预配置 SYS_CTRL2（使能库仑计数器，但暂不开启 FET） --------------------
    // 先写入 0x40 = 01000000，仅设置 CC_EN = 1，开启连续库仑计数模式
    //   status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, (1<<6));
		//   bit7 (DELAY_DIS) = 延时禁用位 0为正常 按照OV/UV/OCD/SCD寄存器的设定来触发 1为固定250ms
		//   bit6 (CC_EN) = 库仑计连续计数使能 
    //   bit5 (CC_ONESHOT) = 库仑计单次计数使能 (250ms一次，同bit6)
    //   bit4-2 (RSVD) = 0 建议为0
    //   bit1	(DSG_ON) = 0 放电控制 0关闭 1开启
		//   bit0 (CHG_ON) = 0 充电控制 0关闭 1开启
		//2026年4月23日 暂时不是使能库仑计连续集束
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, 0x40);   
    if (status == 0) {
		*reg_error = BQ76920_SYS_CTRL2;   // 修正：原为 BQ76920_SYS_STAT
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_SYS_CTRL2;   // 修正：原为 BQ76920_SYS_STAT
		return 1 ; 
		}
    //Serial_Printf("SYS_CTRL2 = 0x%02X\r\n", reg_val);

    //读取工厂校准参数（仅用于调试/电压计算）
    status = BQ76920_ReadReg(BQ76920_ADCGAIN1, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_ADCGAIN1;
		return 1 ; 
		}
		//Serial_Printf("ADCGAIN1 = 0x%02X\r\n", reg_val);
    status = BQ76920_ReadReg(BQ76920_ADCGAIN2, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_ADCGAIN2;
		return 1 ; 
		}
		//Serial_Printf("ADCGAIN2 = 0x%02X\r\n", reg_val);
    status = BQ76920_ReadReg(BQ76920_ADCOFFSET, &reg_val);
    if (status == 0) {
		*reg_error = BQ76920_ADCOFFSET;
		return 1 ; 
		}
		//Serial_Printf("ADCOFFSET = 0x%02X\r\n", reg_val);
/*
    // 读取开启 FET 前的最终 SYS_STAT，确认无故障
    status = BQ76920_ReadReg(BQ76920_SYS_STAT, &reg_val);
		if (status == 0) {
		*reg = BQ76920_SYS_STAT;
		return 1 ; 
		}
    if (status) Serial_Printf("Pre-FET SYS_STAT = 0x%02X\r\n", reg_val);
		 //我感觉应该在主函数里面先判断是否满足充放电条件在进行开启
		
    // -------------------- 第 6 步：开启 FET，使能充放电回路 --------------------
    // SYS_CTRL2 寄存器 (0x05)
    // 写入 0x63 = 01100011
    //   bit7 (DELAY_DIS) = 0   -> 正常保护延迟（不禁用）
    //   bit6 (CC_EN)     = 1   -> 开启连续库仑计数
    //   bit5 (CC_ONESHOT)= 0   -> 连续模式下此位无效
    //   bit4-2 (RSVD)    = 000 -> 建议写入 0
    //   bit1 (DSG_ON)    = 1   -> 开启放电 FET
    //   bit0 (CHG_ON)    = 1   -> 开启充电 FET
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, 0x63);
    if (status == 0) {
		*reg = BQ76920_SYS_STAT;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &reg_val);
    if (status == 0) {
		*reg = BQ76920_SYS_STAT;
		return 1 ; 
		}
    Serial_Printf("SYS_CTRL2 (FET ON) = 0x%02X\r\n", reg_val);
*/

/*


		
		
    // -------------------- 示例：读取第 1 节电芯电压验证 --------------------
    uint16_t vcell1 = 0;
    uint8_t hi, lo;
    status = BQ76920_ReadReg(BQ76920_VC1_HI, &hi);
    if (status == 0) {
		*reg = BQ76920_VC1_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_VC1_LO, &lo);
    if (status == 0) {
		*reg = BQ76920_VC1_LO;
		return 1 ; 
		}
    vcell1 = ( (uint16_t)hi << 8 ) | lo;
    Serial_Printf("VC1 raw = 0x%04X\r\n", vcell1);
*/
		*reg_error = 0xff;
		return 0;
}

/**
 * @brief BQ76920 初始化（仅开启 ADC，不使能 FET 和库仑计数器）
 * @param reg_error 输出参数，出错时指向错误寄存器地址；成功时设为 0xFF
 * @note    I2C addr 0x08, CRC-8 poly 0x07, 5-cell config
 */
uint8_t BQ76920_Init_NoFET_NoCC(uint8_t *reg_error)
{
    uint8_t reg_val;
    uint8_t status;

    BQ76920_GetOffset();

    // 读取 SYS_STAT 寄存器，查看上电后是否存在硬件故障标志
    status = BQ76920_ReadReg(BQ76920_SYS_STAT, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_SYS_STAT;
        return 1;
    }
    status = BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFF);
    if (status == 0) {
        *reg_error = BQ76920_SYS_STAT;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_SYS_STAT, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_SYS_STAT;
        return 1;
    }
    //Serial_Printf("SYS_STAT Ready: 0x%02X\r\n", reg_val);

    //   bit4-3 (SCD_DELAY) = 01 -> 短路延迟 100 µs (00:50µs, 01:100µs, 10:200µs, 11:400µs)
    // PROTECT1 (短路保护)
    status = BQ76920_WriteReg(BQ76920_PROTECT1, 0x8C);
    if (status == 0) {
        *reg_error = BQ76920_PROTECT1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_PROTECT1, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_PROTECT1;
        return 1;
    }
    //Serial_Printf("PROTECT1 = 0x%02X\r\n", reg_val);

    //   bit3-0 (OCD_T) = 1011  -> 阈值档位 3（与 RSNS=1 配合，过流阈值约为 44.5mV）
    status = BQ76920_WriteReg(BQ76920_PROTECT2, 0x0B);
    if (status == 0) {
        *reg_error = BQ76920_PROTECT2;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_PROTECT2, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_PROTECT2;
        return 1;
    }
    //Serial_Printf("PROTECT2 = 0x%02X\r\n", reg_val);

    // PROTECT3 (过压/欠压延迟)
    status = BQ76920_WriteReg(BQ76920_PROTECT3, 0x50);
    if (status == 0) {
        *reg_error = BQ76920_PROTECT3;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_PROTECT3, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_PROTECT3;
        return 1;
    }
    //Serial_Printf("PROTECT3 = 0x%02X\r\n", reg_val);

    // 根据增益/偏移计算，此值对应约 4.20V 的过压保护点（用户根据电池规格调整）
    status = BQ76920_WriteReg(BQ76920_OV_TRIP, 0xAF);
    if (status == 0) {
        *reg_error = BQ76920_OV_TRIP;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_OV_TRIP, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_OV_TRIP;
        return 1;
    }
    //Serial_Printf("OV_TRIP = 0x%02X\r\n", reg_val);

    // 0x96 = 10010110 约等于 2.5V欠压数值
    status = BQ76920_WriteReg(BQ76920_UV_TRIP, 0x96);
    if (status == 0) {
        *reg_error = BQ76920_UV_TRIP;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_UV_TRIP, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_UV_TRIP;
        return 1;
    }
    //Serial_Printf("UV_TRIP = 0x%02X\r\n", reg_val);

    // -------------------- 第 3 步：配置库仑计数器基础寄存器 --------------------
    // CC_CFG 寄存器 (0x0B)：数据手册强制要求写入 0x19 以保证库仑计数器性能
    status = BQ76920_WriteReg(BQ76920_CC_CFG, 0x19);
    if (status == 0) {
        *reg_error = BQ76920_CC_CFG;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CC_CFG, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_CC_CFG;
        return 1;
    }
    //Serial_Printf("CC_CFG = 0x%02X\r\n", reg_val);

    // -------------------- 第 4 步：配置 SYS_CTRL1（开启 ADC 和温度测量）--------------------
    // SYS_CTRL1 = 0x18: ADC_EN=1, TEMP_SEL=1
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL1, (1 << 4) | (1 << 3));
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL1, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL1;
        return 1;
    }
    //Serial_Printf("SYS_CTRL1 = 0x%02X\r\n", reg_val);

    // 等待 ADC 稳定
    Delay_ms(300);

    // -------------------- 第 5 步：配置 SYS_CTRL2（不开启 FET，不使能 CC）--------------------
    // SYS_CTRL2 = 0x00:
    //   bit7 DELAY_DIS = 0   (正常保护延迟)
    //   bit6 CC_EN     = 0   (不使能库仑计数器)
    //   bit5 CC_ONESHOT= 0
    //   bit4-2 RSVD    = 0
    //   bit1 DSG_ON    = 0   (放电 FET 关闭)
    //   bit0 CHG_ON    = 0   (充电 FET 关闭)
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, 0x00);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }
    //Serial_Printf("SYS_CTRL2 (FETs OFF, CC OFF) = 0x%02X\r\n", reg_val);

    // -------------------- 可选：读取校准参数（保留原功能）--------------------
    status = BQ76920_ReadReg(BQ76920_ADCGAIN1, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_ADCGAIN1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_ADCGAIN2, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_ADCGAIN2;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_ADCOFFSET, &reg_val);
    if (status == 0) {
        *reg_error = BQ76920_ADCOFFSET;
        return 1;
    }

    // 成功返回
    *reg_error = 0xFF;
    return 0;
}


uint8_t VCC_BT_ALL_MV (uint16_t *vcc_0 , uint16_t *vcc_1, uint16_t *vcc_2,
                 uint16_t *vcc_3, uint16_t *vcc_4 ,uint8_t *reg_error)
{
    uint8_t hi, lo;
    uint8_t status;
    uint16_t raw_adc;
    uint16_t voltage_mv;
		

    // 固定校准值（根据您提供的数据）
    //int GAIN = 378;          // uV/LSB
    //int16_t ADC_offset = 41;   // mV
		//定义已经移动至文件开头

    // 读取并计算 VC1
    status = BQ76920_ReadReg(BQ76920_VC1_HI, &hi);
    if (status == 0) {   // 修正：原为 status != 0
		*reg_error = BQ76920_VC1_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_VC1_LO, &lo);
    if (status == 0) {   
		*reg_error = BQ76920_VC1_LO;
		return 1 ; 
		}
    raw_adc = ((uint16_t)hi << 8) | lo;          // 14位原始ADC值
    voltage_mv = (uint16_t)(((uint32_t)raw_adc * GAIN) / 1000) + ADC_offset; // 转换为毫伏值
    *vcc_0 = voltage_mv;
		
    // 读取并计算 VC2
    status = BQ76920_ReadReg(BQ76920_VC2_HI, &hi);
    if (status == 0) {
		*reg_error = BQ76920_VC2_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_VC2_LO, &lo);
    if (status == 0) {
		*reg_error = BQ76920_VC2_LO;
		return 1 ; 
		}
    raw_adc = ((uint16_t)hi << 8) | lo;
    voltage_mv = (uint16_t)(((uint32_t)raw_adc * GAIN) / 1000) + ADC_offset;
    *vcc_1 = voltage_mv;

    // 读取并计算 VC3
    status = BQ76920_ReadReg(BQ76920_VC3_HI, &hi);
    if (status == 0) {
		*reg_error = BQ76920_VC3_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_VC3_LO, &lo);
    if (status == 0) {
		*reg_error = BQ76920_VC3_LO;
		return 1 ; 
		}
    raw_adc = ((uint16_t)hi << 8) | lo;
    voltage_mv = (uint16_t)(((uint32_t)raw_adc * GAIN) / 1000) + ADC_offset;
    *vcc_2 = voltage_mv;

    // 读取并计算 VC4
    status = BQ76920_ReadReg(BQ76920_VC4_HI, &hi);
    if (status == 0) {
		*reg_error = BQ76920_VC4_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_VC4_LO, &lo);
    if (status == 0) {
		*reg_error = BQ76920_VC4_LO;
		return 1 ; 
		}
    raw_adc = ((uint16_t)hi << 8) | lo;
    voltage_mv = (uint16_t)(((uint32_t)raw_adc * GAIN) / 1000) + ADC_offset;
    *vcc_3 = voltage_mv;

    // 读取并计算 VC5
    status = BQ76920_ReadReg(BQ76920_VC5_HI, &hi);
    if (status == 0) {
		*reg_error = BQ76920_VC5_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_VC5_LO, &lo);
    if (status == 0) {
		*reg_error = BQ76920_VC5_LO;
		return 1 ; 
		}
    raw_adc = ((uint16_t)hi << 8) | lo;
    voltage_mv = (uint16_t)(((uint32_t)raw_adc * GAIN) / 1000) + ADC_offset;
    *vcc_4 = voltage_mv;
		*reg_error = 	0xff;
		return 0;
}

//一般来讲除了测试的时候很少用到这个函数
//因为直接读取寄存器的值用于计算单节电池的电压差的代码难度较大
void VCC_BT_ALL_RAW (uint16_t *vcc_0_raw , uint16_t *vcc_1_raw, uint16_t *vcc_2_raw,
                 uint16_t *vcc_3_raw, uint16_t *vcc_4_raw)
{
    uint8_t hi, lo;
    uint8_t status;

    // 输出原始 VC1 寄存器值
    status = BQ76920_ReadReg(BQ76920_VC1_HI, &hi);
    if (!status) { Serial_Printf("Read VC1_HI_RAW failed\r\n"); return; }
    status = BQ76920_ReadReg(BQ76920_VC1_LO, &lo);
    if (!status) { Serial_Printf("Read VC1_LO_RAW failed\r\n"); return; }
    *vcc_0_raw = ((uint16_t)hi << 8) | lo;          // 14位原始值


    // 输出原始 VC2 寄存器值
    status = BQ76920_ReadReg(BQ76920_VC2_HI, &hi);
    if (!status) { Serial_Printf("Read VC2_HI_RAW failed\r\n"); return; }
    status = BQ76920_ReadReg(BQ76920_VC2_LO, &lo);
    if (!status) { Serial_Printf("Read VC2_LO_RAW failed\r\n"); return; }
    *vcc_1_raw = ((uint16_t)hi << 8) | lo;


    // 输出原始 VC3 寄存器值
    status = BQ76920_ReadReg(BQ76920_VC3_HI, &hi);
    if (!status) { Serial_Printf("Read VC3_HI_RAW failed\r\n"); return; }
    status = BQ76920_ReadReg(BQ76920_VC3_LO, &lo);
    if (!status) { Serial_Printf("Read VC3_LO_RAW failed\r\n"); return; }
    *vcc_2_raw = ((uint16_t)hi << 8) | lo;


    // 输出原始 VC4 寄存器值
    status = BQ76920_ReadReg(BQ76920_VC4_HI, &hi);
    if (!status) { Serial_Printf("Read VC4_HI_RAW failed\r\n"); return; }
    status = BQ76920_ReadReg(BQ76920_VC4_LO, &lo);
    if (!status) { Serial_Printf("Read VC4_LO_RAW failed\r\n"); return; }
    *vcc_3_raw = ((uint16_t)hi << 8) | lo;


    // 输出原始 VC5 寄存器值
    status = BQ76920_ReadReg(BQ76920_VC5_HI, &hi);
    if (!status) { Serial_Printf("Read VC5_HI_RAW failed\r\n"); return; }
    status = BQ76920_ReadReg(BQ76920_VC5_LO, &lo);
    if (!status) { Serial_Printf("Read VC5_LO_RAW failed\r\n"); return; }
    *vcc_4_raw = ((uint16_t)hi << 8) | lo;

}

	
//获取电池总电压，以原始值的方式输出
void VCC_BAT_RAW (uint16_t *bat){
	  uint8_t hi, lo;
    uint8_t status;
		status = BQ76920_ReadReg(BQ76920_BAT_HI, &hi);
    if (!status) { Serial_Printf("Read BAT_HI failed\r\n"); return; }
    status = BQ76920_ReadReg(BQ76920_BAT_LO, &lo);
    if (!status) { Serial_Printf("Read BAT_LO failed\r\n"); return; }
    *bat = ((uint16_t)hi << 8) | lo;

}

//获取电池总电压，并且转换为毫伏
uint8_t VCC_BAT_MV (uint16_t *bat, uint8_t *reg_error){
	  uint8_t hi, lo;
    uint8_t status;
		uint16_t bat_raw;
		uint32_t product_uv;
		uint16_t voltage_mv;
		status = BQ76920_ReadReg(BQ76920_BAT_HI, &hi);
    if (status == 0) {  
		*reg_error = BQ76920_BAT_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_BAT_LO, &lo);
		if (status == 0) {   
		*reg_error = BQ76920_BAT_LO;
		return 1 ; 
		}
    bat_raw = ((uint16_t)hi << 8) | lo;
		product_uv = (uint32_t)bat_raw;
		voltage_mv = ((4 * GAIN * product_uv) / 1000) + (5 * ADC_offset);
		*bat = voltage_mv;
		*reg_error = 0xff;
		return 0;

}

//获取TS1位置热敏电阻的阻值，并计算成摄氏度返回
uint8_t TemperaTure_TS1 (float *ts1 , uint8_t *reg_error){
    uint8_t hi, lo;
    uint16_t ts1_raw;
    uint8_t status;
    float v_ts, r_therm;
		*ts1 =  -273.15f;

		status = BQ76920_ReadReg(BQ76920_TS1_HI, &hi);
    if (status == 0) {   
		*reg_error = BQ76920_TS1_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_TS1_LO, &lo);
		if (status == 0) {   
		*reg_error = BQ76920_TS1_LO;
		return 1 ; 
		}

    // 组合原始 ADC 值
    ts1_raw = ((uint16_t)hi << 8) | lo;

    // 计算 TS1 引脚电压（LSB = 382 μV）
    v_ts = ts1_raw * 0.000382f;

    // 电压必须在 (0, 3.3) 范围内，否则无效
    if (v_ts <= 0.0f || v_ts >= 3.3f) {
        *ts1 = -273.15f;
				*reg_error = 0xF1;
        return 1;
    }

    // 计算热敏电阻阻值（上拉 10kΩ 到 3.3V）
    r_therm = 10000.0f * v_ts / (3.3f - v_ts);

    // 阻值合理性检查（防止短路或开路）
    if (r_therm < 100.0f || r_therm > 50000.0f) {
        *ts1 = -273.15f;
				*reg_error = 0xF2;
        return 1;
    }

    // B 值公式计算温度（假设 103AT 热敏电阻，B=3435，R0=10kΩ@25℃）
    const float B = 3435.0f;
    const float T0 = 298.15f;       // 25掳C 基准温度 (开尔文)
    const float R0 = 10000.0f;
    float t_inv = 1.0f / T0 + (1.0f / B) * logf(r_therm / R0);
    float temp_k = 1.0f / t_inv;
    float temp_c = temp_k - 273.15f;
		*reg_error = 0xFF;
    *ts1 = temp_c;
		return 0 ;
}
uint8_t CC_Ready_Enable(uint8_t *reg_error)
{
    uint8_t status;
    uint8_t ctrl2;

    // 1. 读取 SYS_CTRL2 寄存器
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &ctrl2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 2. 如果 CC_Ready 位已经是 1，直接返回成功
    if (ctrl2 & (1 << 5)) {
        *reg_error = 0xff;
        return 0;
    }

    // 3. 置位 CC_Ready 位 (第5位)
    ctrl2 |= (1 << 5);

    // 4. 写回寄存器
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, ctrl2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 5. 验证写入是否成功
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &ctrl2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 6. 检查位是否真的置位成功
    if (ctrl2 & (1 << 5)) {
        *reg_error = 0xff;
        return 0;
    } else {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }
}

//读取放电和充电电流，按照充电为正，放电为负的方式输出
//使用这个函数的前提是寄存器里面已经准备好了数据
//一般来讲都是连续使能寄存器的时候读取的
uint8_t CC_A(float *CC_A , uint8_t *reg_error){
		uint8_t hi, lo;
    uint8_t status;
		int16_t cc_raw;
		float cc_r;
	  float cc_w;
		
		status = BQ76920_ReadReg(BQ76920_CC_HI, &hi);
    if (status == 0) {   
		*reg_error = BQ76920_CC_HI;
		return 1 ; 
		}
    status = BQ76920_ReadReg(BQ76920_CC_LO, &lo);
    if (status == 0) {   
		*reg_error = BQ76920_CC_LO;
		return 1; 
		}
    cc_raw = ((int16_t)hi << 8) | lo;
		cc_r = ((cc_raw * g_cc_lsb_uv) / 1000 );
		cc_w = ((cc_r)/ 5);
		*CC_A = cc_w;
		
		*reg_error = 0xff;
		return 0;
		
}



//读取库仑计的原始值
//建议弃用
uint8_t CC_RAW_1(int16_t *CC_raw)
{
		uint8_t hi, lo;
    uint8_t status;
		//int16_t cc_raw;

		status = BQ76920_ReadReg(BQ76920_CC_HI, &hi);
    if (!status) { Serial_Printf("Read CC_HI failed\r\n"); return 0; }
    status = BQ76920_ReadReg(BQ76920_CC_LO, &lo);
    if (!status) { Serial_Printf("Read CC_LO failed\r\n"); return 0; }
    *CC_raw = ((int16_t)hi << 8) | lo;
    return 1;
}

uint8_t DSG_ON(uint8_t *reg_error) {
    uint8_t status;
    uint8_t CTRL2;

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 如果 DSG 已经是 ON 状态，直接成功返回
    if (CTRL2 & (1 << 1)) {
        *reg_error = 0xff;
        return 0;
    }

    // 需要开启 DSG
    CTRL2 |= (1 << 1);
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 验证写入是否成功
    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    *reg_error = 0xff;
    return 0;
}

uint8_t DSG_OFF(uint8_t *reg_error) {
    uint8_t status;
    uint8_t CTRL2;

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 如果 DSG 已经是 OFF 状态，直接成功返回
    if ((CTRL2 & (1 << 1)) == 0) {
        *reg_error = 0xff;
        return 0;
    }

    // 需要关闭 DSG
    CTRL2 &= ~(1 << 1);
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    Serial_Printf("SYS_CTRL2 = 0x%02X\r\n", CTRL2);
    *reg_error = 0xff;
    return 0;
}

uint8_t CHG_ON(uint8_t *reg_error) {
    uint8_t status;
    uint8_t CTRL2;

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 如果 CHG 已经是 ON 状态，直接成功返回
    if (CTRL2 & (1 << 0)) {
        *reg_error = 0xff;
        return 0;
    }

    // 需要开启 CHG
    CTRL2 |= (1 << 0);
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    Serial_Printf("SYS_CTRL2 = 0x%02X\r\n", CTRL2);
    *reg_error = 0xff;
    return 0;
}

uint8_t CHG_OFF(uint8_t *reg_error) {
    uint8_t status;
    uint8_t CTRL2;

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    // 如果 CHG 已经是 OFF 状态，直接成功返回
    if ((CTRL2 & (1 << 0)) == 0) {
        *reg_error = 0xff;
        return 0;
    }

    // 需要关闭 CHG
    CTRL2 &= ~(1 << 0);
    status = BQ76920_WriteReg(BQ76920_SYS_CTRL2, CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    status = BQ76920_ReadReg(BQ76920_SYS_CTRL2, &CTRL2);
    if (status == 0) {
        *reg_error = BQ76920_SYS_CTRL2;
        return 1;
    }

    Serial_Printf("SYS_CTRL2 = 0x%02X\r\n", CTRL2);
    *reg_error = 0xff;
    return 0;
}

//电池均衡寄存器状态读取函数
uint8_t cell_status_raw_all (uint8_t *reg_error){
		uint8_t status = 0;
		uint8_t raw = 0;
		status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
		if (status == 0) {   
    *reg_error = BQ76920_CELLBAL1;
    return 1;
		}
		*reg_error = 0xff;
		return 0;
		
}

//单独开启当个单个电池均衡寄存器函数
/*

该寄存器的高3位为保留位，后5位为电池均衡的控制位，注意，相邻两个电池的
均衡功能不能同时开启
*/
uint8_t cell_1_on (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 |= (1 << 0);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_1_off (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 &= ~(1 << 0);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_2_on (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 |= (1 << 1);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_2_off (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 &= ~(1 << 1);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_3_on (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 |= (1 << 2);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_3_off (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 &= ~(1 << 2);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_4_on (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 |= (1 << 3);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_4_off (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 &= ~(1 << 3);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_5_on (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 |= (1 << 4);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

uint8_t cell_5_off (uint8_t *reg_error){
    uint8_t status = 0;
    uint8_t raw = 0;
    uint8_t raw_1 = 0;
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    raw_1 = raw;
    raw_1 &= ~(1 << 4);
    if(raw_1 == raw ){
        *reg_error = 0xff;
        return 0;
    }
    status = BQ76920_WriteReg(BQ76920_CELLBAL1, raw_1);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    status = BQ76920_ReadReg(BQ76920_CELLBAL1, &raw);
    if (status == 0) {   
        *reg_error = BQ76920_CELLBAL1;
        return 1;
    }
    if(raw_1 == raw ){
        //写入成功
        *reg_error = 0xff;
        return 0;		
    }
    *reg_error = BQ76920_CELLBAL1;
    return 1;
}

//读取系统状态寄存器，方便进入中断
uint8_t status_reg (uint8_t *SYS_REG ,uint8_t *reg_error){
		uint8_t status = 0;
		uint8_t raw = 0;
		status = BQ76920_ReadReg(BQ76920_SYS_STAT, &raw);
		if (status == 0) {   
				*reg_error = BQ76920_SYS_STAT;
				*SYS_REG = 0;
				return 1;
    }
		*SYS_REG = raw;
		*reg_error = 0xff;
		return 0;

}
