/* hcsr04.c -- HC-SR04 driver: 10 us trigger pulse, then time the Echo high
   pulse with the DWT cycle counter (distance = echo_us / 58 cm).

   Wiring note: HC-SR04 is a 5 V part. Power VCC from 5 V, and because Echo
   idles/drives at 5 V, drop it to 3.3 V with a divider before PA8 or the pin
   can be damaged. Trig driven at 3.3 V is read fine by the module.
   Trig = PB0 (reuses the old IR pin), Echo = PA8 (via divider).
   hcsr04_init() configures both pins itself via HAL_GPIO_Init, so it works
   regardless of what the CubeMX .ioc / gpio.c set for them (the .ioc still
   lists PB0 as the old IR_IN input; that is harmless and gets overridden). */
#include "hcsr04.h"
#include "main.h"

#define TRIG_PORT GPIOB
#define TRIG_PIN  GPIO_PIN_0
#define ECHO_PORT GPIOA
#define ECHO_PIN  GPIO_PIN_8
#define TIMEOUT_US 38000U          /* ~6.5 m round trip => out of range */

static inline uint32_t cyc(void)            { return DWT->CYCCNT; }
static inline uint32_t us2cyc(uint32_t us)  { return us * (SystemCoreClock / 1000000U); }
static void busy_us(uint32_t us) { uint32_t t = cyc(); while (cyc() - t < us2cyc(us)) {} }

void hcsr04_init(void)
{
    CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
    DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;

    GPIO_InitTypeDef g = {0};
    g.Pin = TRIG_PIN; g.Mode = GPIO_MODE_OUTPUT_PP; g.Pull = GPIO_NOPULL;
    g.Speed = GPIO_SPEED_FREQ_LOW;
    HAL_GPIO_Init(TRIG_PORT, &g);
    g.Pin = ECHO_PIN; g.Mode = GPIO_MODE_INPUT; g.Pull = GPIO_NOPULL;
    HAL_GPIO_Init(ECHO_PORT, &g);
    HAL_GPIO_WritePin(TRIG_PORT, TRIG_PIN, GPIO_PIN_RESET);
}

uint32_t hcsr04_read_cm(void)
{
    HAL_GPIO_WritePin(TRIG_PORT, TRIG_PIN, GPIO_PIN_RESET); busy_us(2);
    HAL_GPIO_WritePin(TRIG_PORT, TRIG_PIN, GPIO_PIN_SET);   busy_us(10);
    HAL_GPIO_WritePin(TRIG_PORT, TRIG_PIN, GPIO_PIN_RESET);

    uint32_t t0 = cyc();
    while (HAL_GPIO_ReadPin(ECHO_PORT, ECHO_PIN) == GPIO_PIN_RESET)
        if (cyc() - t0 > us2cyc(TIMEOUT_US)) return 0;     /* no rising edge */
    uint32_t start = cyc();
    while (HAL_GPIO_ReadPin(ECHO_PORT, ECHO_PIN) == GPIO_PIN_SET)
        if (cyc() - start > us2cyc(TIMEOUT_US)) return 0;   /* stuck high */

    uint32_t us = (cyc() - start) / (SystemCoreClock / 1000000U);
    return us / 58U;                                        /* 58 us per cm */
}
