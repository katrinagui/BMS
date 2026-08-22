/**
 * @file    BQ76920_Reg.h
 * @brief   BQ76920 register addresses and control bits.
 */
#ifndef BMS_BQ76920_REG_H
#define BMS_BQ76920_REG_H

#define BQ76920_I2C_ADDRESS       0x08U

#define BQ76920_SYS_STAT          0x00U
#define BQ76920_CELLBAL1          0x01U
#define BQ76920_SYS_CTRL1         0x04U
#define BQ76920_SYS_CTRL2         0x05U
#define BQ76920_PROTECT1          0x06U
#define BQ76920_PROTECT2          0x07U
#define BQ76920_PROTECT3          0x08U
#define BQ76920_OV_TRIP           0x09U
#define BQ76920_UV_TRIP           0x0AU
#define BQ76920_CC_CFG            0x0BU
#define BQ76920_VC1_HI            0x0CU
#define BQ76920_VC1_LO            0x0DU
#define BQ76920_VC2_HI            0x0EU
#define BQ76920_VC2_LO            0x0FU
#define BQ76920_VC3_HI            0x10U
#define BQ76920_VC3_LO            0x11U
#define BQ76920_VC4_HI            0x12U
#define BQ76920_VC4_LO            0x13U
#define BQ76920_VC5_HI            0x14U
#define BQ76920_VC5_LO            0x15U
#define BQ76920_BAT_HI            0x2AU
#define BQ76920_BAT_LO            0x2BU
#define BQ76920_TS1_HI            0x2CU
#define BQ76920_TS1_LO            0x2DU
#define BQ76920_CC_HI             0x32U
#define BQ76920_CC_LO             0x33U
#define BQ76920_ADCGAIN1          0x50U
#define BQ76920_ADCOFFSET         0x51U
#define BQ76920_ADCGAIN2          0x59U

#define BQ76920_CTRL2_CC_EN       (1U << 6)
#define BQ76920_CTRL2_DSG_ON      (1U << 1)
#define BQ76920_CTRL2_CHG_ON      (1U << 0)

#define BQ76920_STAT_OV           (1U << 2)
#define BQ76920_STAT_UV           (1U << 3)

#endif /* BMS_BQ76920_REG_H */
