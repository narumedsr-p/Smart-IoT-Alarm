/* ds1302.c -- DS1302 RTC 3-wire bit-bang driver (M4, T4.2).
   Pins (NUCLEO-F411RE): CE=PC0, IO=PC1 (bidir), SCLK=PC2.
   Microsecond timing via DWT cycle counter; see the design doc. */
#include "ds1302.h"
#include "main.h"          /* RTC_CE/IO/SCLK pin macros, HAL */

/* --- us delay using DWT CYCCNT (enabled in ds1302_init) --- */
static inline void delay_us(uint32_t us)
{
    uint32_t start = DWT->CYCCNT;
    uint32_t ticks = us * (SystemCoreClock / 1000000U);
    while ((DWT->CYCCNT - start) < ticks) { }
}

#define CE_H()   HAL_GPIO_WritePin(RTC_CE_GPIO_Port,   RTC_CE_Pin,   GPIO_PIN_SET)
#define CE_L()   HAL_GPIO_WritePin(RTC_CE_GPIO_Port,   RTC_CE_Pin,   GPIO_PIN_RESET)
#define CLK_H()  HAL_GPIO_WritePin(RTC_SCLK_GPIO_Port, RTC_SCLK_Pin, GPIO_PIN_SET)
#define CLK_L()  HAL_GPIO_WritePin(RTC_SCLK_GPIO_Port, RTC_SCLK_Pin, GPIO_PIN_RESET)
#define IO_W(b)  HAL_GPIO_WritePin(RTC_IO_GPIO_Port,   RTC_IO_Pin, (b) ? GPIO_PIN_SET : GPIO_PIN_RESET)
#define IO_R()   (HAL_GPIO_ReadPin(RTC_IO_GPIO_Port,   RTC_IO_Pin) == GPIO_PIN_SET)

static void io_mode(bool output)
{
    GPIO_InitTypeDef g = {0};
    g.Pin = RTC_IO_Pin;
    g.Mode = output ? GPIO_MODE_OUTPUT_PP : GPIO_MODE_INPUT;
    g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(RTC_IO_GPIO_Port, &g);
}

/* write 8 bits LSB-first on IO, clocking SCLK low->high */
static void write_byte(uint8_t v)
{
    io_mode(true);
    for (int i = 0; i < 8; i++) {
        IO_W(v & 1u);
        v >>= 1;
        delay_us(1);
        CLK_H();
        delay_us(1);
        CLK_L();
    }
}

/* read 8 bits LSB-first; data changes on SCLK falling edge */
static uint8_t read_byte(void)
{
    uint8_t v = 0;
    io_mode(false);
    for (int i = 0; i < 8; i++) {
        if (IO_R()) v |= (1u << i);
        delay_us(1);
        CLK_H();
        delay_us(1);
        CLK_L();          /* DS1302 shifts out next bit on this falling edge */
    }
    return v;
}

static uint8_t reg_read(uint8_t cmd)
{
    CE_H(); delay_us(1);
    write_byte(cmd | 0x01u);      /* read bit */
    uint8_t v = read_byte();
    CE_L(); delay_us(1);
    return v;
}

static void reg_write(uint8_t cmd, uint8_t val)
{
    CE_H(); delay_us(1);
    write_byte(cmd & ~0x01u);     /* write bit */
    write_byte(val);
    CE_L(); delay_us(1);
}

static uint8_t bcd2bin(uint8_t b) { return (uint8_t)((b >> 4) * 10 + (b & 0x0F)); }
static uint8_t bin2bcd(uint8_t b) { return (uint8_t)(((b / 10) << 4) | (b % 10)); }

void ds1302_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CYCCNT = 0;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    CE_L();
    CLK_L();
    reg_write(0x8E, 0x00);        /* clear write-protect */
    /* clear clock-halt (CH, bit7 of seconds) while keeping current seconds */
    uint8_t s = reg_read(0x81);
    if (s & 0x80u) reg_write(0x80, s & 0x7Fu);
}

bool ds1302_get_time(rtc_time_t *t)
{
    t->ss   = bcd2bin(reg_read(0x81) & 0x7Fu);
    t->mm   = bcd2bin(reg_read(0x83) & 0x7Fu);
    t->hh   = bcd2bin(reg_read(0x85) & 0x3Fu);   /* 24h mode */
    t->day  = bcd2bin(reg_read(0x87) & 0x3Fu);
    t->mon  = bcd2bin(reg_read(0x89) & 0x1Fu);
    t->wday = (uint8_t)(reg_read(0x8B) & 0x07u);
    t->year = bcd2bin(reg_read(0x8D));
    return t->ss < 60 && t->mm < 60 && t->hh < 24;
}

bool ds1302_set_time(const rtc_time_t *t)
{
    if (t->hh > 23 || t->mm > 59 || t->ss > 59 ||
        t->wday < 1 || t->wday > 7 || t->mon < 1 || t->mon > 12)
        return false;
    reg_write(0x8E, 0x00);                 /* WP off */
    reg_write(0x80, bin2bcd(t->ss) & 0x7Fu); /* also clears CH */
    reg_write(0x82, bin2bcd(t->mm));
    reg_write(0x84, bin2bcd(t->hh) & 0x3Fu); /* bit7=0 -> 24h */
    reg_write(0x86, bin2bcd(t->day));
    reg_write(0x88, bin2bcd(t->mon));
    reg_write(0x8A, bin2bcd(t->wday));
    reg_write(0x8C, bin2bcd(t->year));
    reg_write(0x8E, 0x80);                 /* WP on */
    return true;
}

bool ds1302_ram_read(uint8_t addr, uint8_t *buf, uint8_t len)
{
    if ((int)addr + len > DS1302_RAM_SIZE) return false;
    for (uint8_t i = 0; i < len; i++)
        buf[i] = reg_read((uint8_t)(0xC0u + (addr + i) * 2u));
    return true;
}

bool ds1302_ram_write(uint8_t addr, const uint8_t *buf, uint8_t len)
{
    if ((int)addr + len > DS1302_RAM_SIZE) return false;
    reg_write(0x8E, 0x00);                 /* WP off */
    for (uint8_t i = 0; i < len; i++)
        reg_write((uint8_t)(0xC0u + (addr + i) * 2u), buf[i]);
    reg_write(0x8E, 0x80);                 /* WP on */
    return true;
}
