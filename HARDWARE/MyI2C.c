/**
 * @file    MyI2C.c
 * @brief   Software I2C driver on PB6 (SCL) and PB7 (SDA).
 *
 * The pins are open-drain and must have external pull-up resistors. The BMS
 * control task is the only runtime owner of this bus, so no mutex is needed.
 * A bounded SCL-release check prevents a stuck-low clock from being mistaken
 * for a valid transaction.
 */

#include "MyI2C.h"

#include "Delay.h"
#include "stm32f4xx.h"

#define MY_I2C_GPIO                  GPIOB
#define MY_I2C_SCL_PIN               GPIO_Pin_6
#define MY_I2C_SDA_PIN               GPIO_Pin_7
#define MY_I2C_HALF_PERIOD_US         10U
#define MY_I2C_CLOCK_TIMEOUT_US       100U
#define MY_I2C_RECOVERY_CLOCKS        9U

static uint8_t s_clock_release_failed;

static void WriteScl(uint8_t high);
static void WriteSda(uint8_t high);
static uint8_t ReadScl(void);
static uint8_t ReadSda(void);

static void WriteScl(uint8_t high)
{
    uint32_t timeout;

    if (high != 0U)
    {
        MY_I2C_GPIO->BSRRL = MY_I2C_SCL_PIN;
        timeout = MY_I2C_CLOCK_TIMEOUT_US;
        while ((ReadScl() == 0U) && (timeout > 0U))
        {
            delay_us(1U);
            timeout--;
        }
        if (timeout == 0U)
        {
            s_clock_release_failed = 1U;
        }
    }
    else
    {
        MY_I2C_GPIO->BSRRH = MY_I2C_SCL_PIN;
    }
    delay_us(MY_I2C_HALF_PERIOD_US);
}

static void WriteSda(uint8_t high)
{
    if (high != 0U)
    {
        MY_I2C_GPIO->BSRRL = MY_I2C_SDA_PIN;
    }
    else
    {
        MY_I2C_GPIO->BSRRH = MY_I2C_SDA_PIN;
    }
    delay_us(MY_I2C_HALF_PERIOD_US);
}

static uint8_t ReadScl(void)
{
    return (MY_I2C_GPIO->IDR & MY_I2C_SCL_PIN) != 0U ? 1U : 0U;
}

static uint8_t ReadSda(void)
{
    return (MY_I2C_GPIO->IDR & MY_I2C_SDA_PIN) != 0U ? 1U : 0U;
}

void MyI2C_Init(void)
{
    GPIO_InitTypeDef gpio;

    RCC_AHB1PeriphClockCmd(RCC_AHB1Periph_GPIOB, ENABLE);

    gpio.GPIO_Pin = MY_I2C_SCL_PIN | MY_I2C_SDA_PIN;
    gpio.GPIO_Mode = GPIO_Mode_OUT;
    gpio.GPIO_OType = GPIO_OType_OD;
    gpio.GPIO_PuPd = GPIO_PuPd_UP;
    gpio.GPIO_Speed = GPIO_Speed_2MHz;
    GPIO_Init(MY_I2C_GPIO, &gpio);

    WriteSda(1U);
    WriteScl(1U);

    if ((ReadScl() == 0U) || (ReadSda() == 0U))
    {
        (void)MyI2C_BusReset();
    }
}

uint8_t MyI2C_BusReset(void)
{
    uint8_t clock;

    s_clock_release_failed = 0U;
    WriteSda(1U);
    for (clock = 0U; clock < MY_I2C_RECOVERY_CLOCKS; clock++)
    {
        WriteScl(0U);
        WriteScl(1U);
    }

    /* Generate a STOP condition to return the slave state machine to idle. */
    WriteSda(0U);
    WriteScl(1U);
    WriteSda(1U);

    if ((s_clock_release_failed != 0U) ||
        (ReadScl() == 0U) || (ReadSda() == 0U))
    {
        return 0U;
    }
    return 1U;
}

void MyI2C_Start(void)
{
    s_clock_release_failed = 0U;
    WriteSda(1U);
    WriteScl(1U);
    WriteSda(0U);
    WriteScl(0U);
}

void MyI2C_Stop(void)
{
    WriteSda(0U);
    WriteScl(1U);
    WriteSda(1U);
}

void MyI2C_SendByte(uint8_t byte)
{
    uint8_t bit;

    for (bit = 0U; bit < 8U; bit++)
    {
        WriteSda((byte & (uint8_t)(0x80U >> bit)) != 0U ? 1U : 0U);
        WriteScl(1U);
        WriteScl(0U);
    }
}

uint8_t MyI2C_ReceiveByte(void)
{
    uint8_t bit;
    uint8_t byte = 0U;

    WriteSda(1U);
    for (bit = 0U; bit < 8U; bit++)
    {
        WriteScl(1U);
        if (ReadSda() != 0U)
        {
            byte |= (uint8_t)(0x80U >> bit);
        }
        delay_us(MY_I2C_HALF_PERIOD_US);
        WriteScl(0U);
    }
    return byte;
}

void MyI2C_SendAck(uint8_t nack)
{
    WriteSda(nack != 0U ? 1U : 0U);
    WriteScl(1U);
    WriteScl(0U);
}

uint8_t MyI2C_ReceiveAck(void)
{
    uint8_t nack;

    WriteSda(1U);
    WriteScl(1U);
    nack = ReadSda();
    delay_us(MY_I2C_HALF_PERIOD_US);
    WriteScl(0U);

    /* A clock that never reached high invalidates the ACK sample. */
    if (s_clock_release_failed != 0U)
    {
        return 1U;
    }
    return nack;
}
