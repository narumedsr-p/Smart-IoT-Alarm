/* ds1302.h -- DS1302 RTC driver contract (M4, T4.2).
   The time struct and RAM API are frozen here so M3's alarm_manager and its
   host tests can build against them before the bit-bang driver exists. */
#ifndef DS1302_H
#define DS1302_H

#include <stdbool.h>
#include <stdint.h>

typedef struct {
    uint8_t year;   /* 0..99 (20YY) */
    uint8_t mon;    /* 1..12 */
    uint8_t day;    /* 1..31 */
    uint8_t hh;     /* 0..23 */
    uint8_t mm;     /* 0..59 */
    uint8_t ss;     /* 0..59 */
    uint8_t wday;   /* 1..7, Mon=1 */
} rtc_time_t;

#define DS1302_RAM_SIZE 31

void ds1302_init(void);
bool ds1302_get_time(rtc_time_t *t);
bool ds1302_set_time(const rtc_time_t *t);
bool ds1302_ram_read(uint8_t addr, uint8_t *buf, uint8_t len);
bool ds1302_ram_write(uint8_t addr, const uint8_t *buf, uint8_t len);

#endif /* DS1302_H */
