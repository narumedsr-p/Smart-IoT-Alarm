/* hcsr04.h -- HC-SR04 ultrasonic distance sensor (M3), the hand-wave input.
   Replaces the KY-032 IR sensor: a hand waved in front changes the measured
   distance, which the wave FSM turns into counts. Returns centimetres. */
#ifndef HCSR04_H
#define HCSR04_H

#include <stdint.h>

void     hcsr04_init(void);
uint32_t hcsr04_read_cm(void);   /* 0 = no echo / out of range */

#endif /* HCSR04_H */
