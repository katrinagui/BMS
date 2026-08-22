/**
 * @file    BQ76920.c
 * @brief   BQ76920 AFE driver with CRC-protected software I2C.
 *
 * The BmsControl task is the only runtime owner of this driver. Multi-byte
 * ADC values are read in one auto-increment I2C transaction so the BQ76920
 * guarantees that each high/low pair is an atomic sample.
 */

#include "BQ76920.h"

#include "BQ76920_Reg.h"
#include "Delay.h"
#include "MyI2C.h"

#include <math.h>
#include <stddef.h>

#define BQ76920_CRC_POLYNOMIAL         0x07U
#define BQ76920_IO_RETRY_COUNT         3U
#define BQ76920_MAX_BLOCK_LENGTH       10U
#define BQ76920_CELL_COUNT             5U
#define BQ76920_ADC_HIGH_MASK          0x3FU
#define BQ76920_CC_LSB_UV              8.44f
#define BQ76920_SENSE_RESISTOR_MOHM    5.0f
#define BQ76920_TS_LSB_V               0.000382f
#define BQ76920_TS_PULLUP_OHM          10000.0f
#define BQ76920_TS_SUPPLY_V            3.3f
#define BQ76920_NTC_BETA               3435.0f
#define BQ76920_NTC_R0_OHM             10000.0f
#define BQ76920_NTC_T0_K               298.15f

#define BQ76920_PROTECT1_VALUE         0x8CU
#define BQ76920_PROTECT2_VALUE         0x0BU
#define BQ76920_PROTECT3_VALUE         0x50U
#define BQ76920_OV_TRIP_VALUE          0xAFU
#define BQ76920_UV_TRIP_VALUE          0x96U
#define BQ76920_CC_CFG_VALUE           0x19U
#define BQ76920_SYS_CTRL1_VALUE        0x18U

static uint16_t s_adc_gain_uv = 378U;
static int16_t s_adc_offset_mv = 44;

static uint8_t CalculateCrc(const uint8_t *data, uint8_t length);
static uint8_t ReadBlock(uint8_t start_register,
                         uint8_t *data,
                         uint8_t length);
static uint8_t ReadCalibration(uint8_t *register_error);
static uint8_t WriteVerified(uint8_t register_address,
                             uint8_t value,
                             uint8_t compare_mask,
                             uint8_t *register_error);
static uint8_t ConfigureDevice(uint8_t sys_ctrl2,
                               uint8_t *register_error);
static uint8_t UpdateControlBit(uint8_t bit,
                                uint8_t enabled,
                                uint8_t *register_error);

static uint8_t CalculateCrc(const uint8_t *data, uint8_t length)
{
    uint8_t crc = 0U;
    uint8_t bit;

    while (length > 0U)
    {
        crc ^= *data;
        data++;
        length--;

        for (bit = 0U; bit < 8U; bit++)
        {
            if ((crc & 0x80U) != 0U)
            {
                crc = (uint8_t)((crc << 1) ^ BQ76920_CRC_POLYNOMIAL);
            }
            else
            {
                crc <<= 1;
            }
        }
    }
    return crc;
}

uint8_t BQ76920_WriteReg(uint8_t register_address, uint8_t data)
{
    uint8_t attempt;
    uint8_t crc_input[3];
    uint8_t crc;

    crc_input[0] = (uint8_t)(BQ76920_I2C_ADDRESS << 1);
    crc_input[1] = register_address;
    crc_input[2] = data;
    crc = CalculateCrc(crc_input, sizeof(crc_input));

    for (attempt = 0U; attempt < BQ76920_IO_RETRY_COUNT; attempt++)
    {
        MyI2C_Start();
        MyI2C_SendByte(crc_input[0]);
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto write_failed;
        }

        MyI2C_SendByte(register_address);
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto write_failed;
        }

        MyI2C_SendByte(data);
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto write_failed;
        }

        MyI2C_SendByte(crc);
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto write_failed;
        }

        MyI2C_Stop();
        return 1U;

write_failed:
        MyI2C_Stop();
        if ((attempt + 1U) < BQ76920_IO_RETRY_COUNT)
        {
            (void)MyI2C_BusReset();
        }
    }
    return 0U;
}

static uint8_t ReadBlock(uint8_t start_register,
                         uint8_t *data,
                         uint8_t length)
{
    uint8_t attempt;
    uint8_t index;
    uint8_t read_address;
    uint8_t received_crc;
    uint8_t expected_crc;
    uint8_t crc_input[2];
    uint8_t temporary[BQ76920_MAX_BLOCK_LENGTH];

    if ((data == NULL) || (length == 0U) ||
        (length > BQ76920_MAX_BLOCK_LENGTH))
    {
        return 0U;
    }

    read_address = (uint8_t)((BQ76920_I2C_ADDRESS << 1) | 1U);
    for (attempt = 0U; attempt < BQ76920_IO_RETRY_COUNT; attempt++)
    {
        MyI2C_Start();
        MyI2C_SendByte((uint8_t)(BQ76920_I2C_ADDRESS << 1));
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto read_failed;
        }

        MyI2C_SendByte(start_register);
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto read_failed;
        }

        MyI2C_Start();
        MyI2C_SendByte(read_address);
        if (MyI2C_ReceiveAck() != 0U)
        {
            goto read_failed;
        }

        for (index = 0U; index < length; index++)
        {
            temporary[index] = MyI2C_ReceiveByte();
            MyI2C_SendAck(0U); /* CRC byte follows every data byte. */
            received_crc = MyI2C_ReceiveByte();

            if (index == 0U)
            {
                crc_input[0] = read_address;
                crc_input[1] = temporary[index];
                expected_crc = CalculateCrc(crc_input, 2U);
            }
            else
            {
                expected_crc = CalculateCrc(&temporary[index], 1U);
            }

            if (received_crc != expected_crc)
            {
                MyI2C_SendAck(1U);
                goto read_failed;
            }

            MyI2C_SendAck((index + 1U) == length ? 1U : 0U);
        }

        MyI2C_Stop();
        for (index = 0U; index < length; index++)
        {
            data[index] = temporary[index];
        }
        return 1U;

read_failed:
        MyI2C_Stop();
        if ((attempt + 1U) < BQ76920_IO_RETRY_COUNT)
        {
            (void)MyI2C_BusReset();
        }
    }
    return 0U;
}

uint8_t BQ76920_ReadReg(uint8_t register_address, uint8_t *data)
{
    return ReadBlock(register_address, data, 1U);
}

static uint8_t ReadCalibration(uint8_t *register_error)
{
    uint8_t gain1;
    uint8_t gain2;
    uint8_t offset;
    uint8_t gain_code;

    if (BQ76920_ReadReg(BQ76920_ADCGAIN1, &gain1) == 0U)
    {
        *register_error = BQ76920_ADCGAIN1;
        return 1U;
    }
    if (BQ76920_ReadReg(BQ76920_ADCGAIN2, &gain2) == 0U)
    {
        *register_error = BQ76920_ADCGAIN2;
        return 1U;
    }
    if (BQ76920_ReadReg(BQ76920_ADCOFFSET, &offset) == 0U)
    {
        *register_error = BQ76920_ADCOFFSET;
        return 1U;
    }

    gain_code = (uint8_t)(((gain1 & 0x0CU) << 1) |
                          ((gain2 & 0xE0U) >> 5));
    s_adc_gain_uv = (uint16_t)(365U + gain_code);
    s_adc_offset_mv = (int16_t)(int8_t)offset;
    return 0U;
}

static uint8_t WriteVerified(uint8_t register_address,
                             uint8_t value,
                             uint8_t compare_mask,
                             uint8_t *register_error)
{
    uint8_t readback;

    if ((BQ76920_WriteReg(register_address, value) == 0U) ||
        (BQ76920_ReadReg(register_address, &readback) == 0U) ||
        ((readback & compare_mask) != (value & compare_mask)))
    {
        *register_error = register_address;
        return 1U;
    }
    return 0U;
}

static uint8_t ConfigureDevice(uint8_t sys_ctrl2,
                               uint8_t *register_error)
{
    uint8_t status;

    if (register_error == NULL)
    {
        return 1U;
    }

    if (ReadCalibration(register_error) != 0U)
    {
        return 1U;
    }
    if (BQ76920_ReadReg(BQ76920_SYS_STAT, &status) == 0U)
    {
        *register_error = BQ76920_SYS_STAT;
        return 1U;
    }
    if ((BQ76920_WriteReg(BQ76920_SYS_STAT, 0xFFU) == 0U) ||
        (BQ76920_ReadReg(BQ76920_SYS_STAT, &status) == 0U))
    {
        *register_error = BQ76920_SYS_STAT;
        return 1U;
    }

    if ((WriteVerified(BQ76920_PROTECT1, BQ76920_PROTECT1_VALUE,
                       0x9FU, register_error) != 0U) ||
        (WriteVerified(BQ76920_PROTECT2, BQ76920_PROTECT2_VALUE,
                       0x7FU, register_error) != 0U) ||
        (WriteVerified(BQ76920_PROTECT3, BQ76920_PROTECT3_VALUE,
                       0xF0U, register_error) != 0U) ||
        (WriteVerified(BQ76920_OV_TRIP, BQ76920_OV_TRIP_VALUE,
                       0xFFU, register_error) != 0U) ||
        (WriteVerified(BQ76920_UV_TRIP, BQ76920_UV_TRIP_VALUE,
                       0xFFU, register_error) != 0U) ||
        (WriteVerified(BQ76920_CC_CFG, BQ76920_CC_CFG_VALUE,
                       0xFFU, register_error) != 0U) ||
        (WriteVerified(BQ76920_SYS_CTRL1, BQ76920_SYS_CTRL1_VALUE,
                       0x18U, register_error) != 0U))
    {
        return 1U;
    }

    /* Cell and temperature ADC data updates on a 250-ms cycle. */
    Delay_ms(300U);

    if (WriteVerified(BQ76920_SYS_CTRL2, sys_ctrl2,
                      0xC3U, register_error) != 0U)
    {
        return 1U;
    }

    *register_error = 0xFFU;
    return 0U;
}

uint8_t BQ76920_Init(uint8_t *register_error)
{
    return ConfigureDevice(BQ76920_CTRL2_CC_EN, register_error);
}

uint8_t BQ76920_Init_NoFET_NoCC(uint8_t *register_error)
{
    return ConfigureDevice(0U, register_error);
}

uint8_t VCC_BT_ALL_MV(uint16_t *cell_1_mv,
                      uint16_t *cell_2_mv,
                      uint16_t *cell_3_mv,
                      uint16_t *cell_4_mv,
                      uint16_t *cell_5_mv,
                      uint8_t *register_error)
{
    uint8_t raw_bytes[10];
    uint16_t converted[BQ76920_CELL_COUNT];
    uint16_t raw;
    uint32_t voltage_uv;
    int32_t voltage_mv;
    uint8_t cell;

    if ((cell_1_mv == NULL) || (cell_2_mv == NULL) ||
        (cell_3_mv == NULL) || (cell_4_mv == NULL) ||
        (cell_5_mv == NULL) || (register_error == NULL))
    {
        return 1U;
    }

    if (ReadBlock(BQ76920_VC1_HI, raw_bytes, sizeof(raw_bytes)) == 0U)
    {
        *register_error = BQ76920_VC1_HI;
        return 1U;
    }

    for (cell = 0U; cell < BQ76920_CELL_COUNT; cell++)
    {
        raw = (uint16_t)(((uint16_t)(raw_bytes[cell * 2U] &
                                     BQ76920_ADC_HIGH_MASK) << 8) |
                         raw_bytes[(cell * 2U) + 1U]);
        voltage_uv = ((uint32_t)raw * s_adc_gain_uv);
        voltage_mv = (int32_t)(voltage_uv / 1000U) + s_adc_offset_mv;
        converted[cell] = voltage_mv > 0 ? (uint16_t)voltage_mv : 0U;
    }

    *cell_1_mv = converted[0];
    *cell_2_mv = converted[1];
    *cell_3_mv = converted[2];
    *cell_4_mv = converted[3];
    *cell_5_mv = converted[4];
    *register_error = 0xFFU;
    return 0U;
}

uint8_t TemperaTure_TS1(float *temperature_c, uint8_t *register_error)
{
    uint8_t raw_bytes[2];
    uint16_t raw;
    float voltage;
    float resistance;
    float inverse_temperature;

    if ((temperature_c == NULL) || (register_error == NULL))
    {
        return 1U;
    }
    if (ReadBlock(BQ76920_TS1_HI, raw_bytes, sizeof(raw_bytes)) == 0U)
    {
        *register_error = BQ76920_TS1_HI;
        return 1U;
    }

    raw = (uint16_t)(((uint16_t)(raw_bytes[0] &
                                 BQ76920_ADC_HIGH_MASK) << 8) |
                     raw_bytes[1]);
    voltage = (float)raw * BQ76920_TS_LSB_V;
    if ((voltage <= 0.0f) || (voltage >= BQ76920_TS_SUPPLY_V))
    {
        *register_error = 0xF1U;
        return 1U;
    }

    resistance = BQ76920_TS_PULLUP_OHM * voltage /
                 (BQ76920_TS_SUPPLY_V - voltage);
    if ((resistance < 100.0f) || (resistance > 50000.0f))
    {
        *register_error = 0xF2U;
        return 1U;
    }

    inverse_temperature = (1.0f / BQ76920_NTC_T0_K) +
                          (logf(resistance / BQ76920_NTC_R0_OHM) /
                           BQ76920_NTC_BETA);
    if (inverse_temperature <= 0.0f)
    {
        *register_error = 0xF3U;
        return 1U;
    }

    *temperature_c = (1.0f / inverse_temperature) - 273.15f;
    *register_error = 0xFFU;
    return 0U;
}

uint8_t CC_A(float *current_a, uint8_t *register_error)
{
    uint8_t raw_bytes[2];
    int16_t raw;

    if ((current_a == NULL) || (register_error == NULL))
    {
        return 1U;
    }
    if (ReadBlock(BQ76920_CC_HI, raw_bytes, sizeof(raw_bytes)) == 0U)
    {
        *register_error = BQ76920_CC_HI;
        return 1U;
    }

    raw = (int16_t)(((uint16_t)raw_bytes[0] << 8) | raw_bytes[1]);
    *current_a = ((float)raw * BQ76920_CC_LSB_UV) /
                 (1000.0f * BQ76920_SENSE_RESISTOR_MOHM);
    *register_error = 0xFFU;
    return 0U;
}

static uint8_t UpdateControlBit(uint8_t bit,
                                uint8_t enabled,
                                uint8_t *register_error)
{
    uint8_t current;
    uint8_t requested;
    uint8_t readback;

    if (register_error == NULL)
    {
        return 1U;
    }
    if (BQ76920_ReadReg(BQ76920_SYS_CTRL2, &current) == 0U)
    {
        *register_error = BQ76920_SYS_CTRL2;
        return 1U;
    }

    requested = enabled != 0U ? (uint8_t)(current | bit) :
                                (uint8_t)(current & (uint8_t)~bit);
    if (requested == current)
    {
        *register_error = 0xFFU;
        return 0U;
    }
    if ((BQ76920_WriteReg(BQ76920_SYS_CTRL2, requested) == 0U) ||
        (BQ76920_ReadReg(BQ76920_SYS_CTRL2, &readback) == 0U) ||
        ((readback & bit) != (requested & bit)))
    {
        *register_error = BQ76920_SYS_CTRL2;
        return 1U;
    }

    *register_error = 0xFFU;
    return 0U;
}

uint8_t DSG_ON(uint8_t *register_error)
{
    return UpdateControlBit(BQ76920_CTRL2_DSG_ON, 1U, register_error);
}

uint8_t DSG_OFF(uint8_t *register_error)
{
    return UpdateControlBit(BQ76920_CTRL2_DSG_ON, 0U, register_error);
}

uint8_t CHG_ON(uint8_t *register_error)
{
    return UpdateControlBit(BQ76920_CTRL2_CHG_ON, 1U, register_error);
}

uint8_t CHG_OFF(uint8_t *register_error)
{
    return UpdateControlBit(BQ76920_CTRL2_CHG_ON, 0U, register_error);
}

uint8_t BQ76920_SetFetState(uint8_t charge_enabled,
                            uint8_t discharge_enabled,
                            uint8_t *register_error)
{
    uint8_t current;
    uint8_t requested;
    uint8_t readback;
    const uint8_t fet_mask = BQ76920_CTRL2_CHG_ON |
                             BQ76920_CTRL2_DSG_ON;

    if (register_error == NULL)
    {
        return 1U;
    }
    if (BQ76920_ReadReg(BQ76920_SYS_CTRL2, &current) == 0U)
    {
        *register_error = BQ76920_SYS_CTRL2;
        return 1U;
    }

    requested = (uint8_t)(current & (uint8_t)~fet_mask);
    if (charge_enabled != 0U)
    {
        requested |= BQ76920_CTRL2_CHG_ON;
    }
    if (discharge_enabled != 0U)
    {
        requested |= BQ76920_CTRL2_DSG_ON;
    }

    if (requested == current)
    {
        *register_error = 0xFFU;
        return 0U;
    }
    if ((BQ76920_WriteReg(BQ76920_SYS_CTRL2, requested) == 0U) ||
        (BQ76920_ReadReg(BQ76920_SYS_CTRL2, &readback) == 0U) ||
        ((readback & fet_mask) != (requested & fet_mask)))
    {
        *register_error = BQ76920_SYS_CTRL2;
        return 1U;
    }

    *register_error = 0xFFU;
    return 0U;
}

uint8_t BQ76920_SetBalanceMask(uint8_t balance_mask,
                               uint8_t *register_error)
{
    uint8_t current;
    uint8_t requested;
    uint8_t readback;

    if (register_error == NULL)
    {
        return 1U;
    }

    balance_mask &= 0x1FU;
    if ((balance_mask & (uint8_t)(balance_mask << 1)) != 0U)
    {
        /* The BQ76920 forbids balancing adjacent cells simultaneously. */
        *register_error = BQ76920_CELLBAL1;
        return 1U;
    }
    if (BQ76920_ReadReg(BQ76920_CELLBAL1, &current) == 0U)
    {
        *register_error = BQ76920_CELLBAL1;
        return 1U;
    }

    requested = (uint8_t)((current & (uint8_t)~0x1FU) | balance_mask);
    if (requested == current)
    {
        *register_error = 0xFFU;
        return 0U;
    }
    if ((BQ76920_WriteReg(BQ76920_CELLBAL1, requested) == 0U) ||
        (BQ76920_ReadReg(BQ76920_CELLBAL1, &readback) == 0U) ||
        ((readback & 0x1FU) != balance_mask))
    {
        *register_error = BQ76920_CELLBAL1;
        return 1U;
    }

    *register_error = 0xFFU;
    return 0U;
}
