/* Host stub for ds1302.h: battery RAM backed by a static array; time is a
   plain struct the test sets directly via alarm_tick(), so get/set are trivial. */
#include "ds1302.h"
#include <string.h>

static uint8_t ram[DS1302_RAM_SIZE];

void ds1302_init(void) {}

bool ds1302_get_time(rtc_time_t *t) { (void)t; return true; }
bool ds1302_set_time(const rtc_time_t *t) { (void)t; return true; }

bool ds1302_ram_read(uint8_t addr, uint8_t *buf, uint8_t len)
{
    if ((int)addr + len > DS1302_RAM_SIZE) return false;
    memcpy(buf, ram + addr, len);
    return true;
}

bool ds1302_ram_write(uint8_t addr, const uint8_t *buf, uint8_t len)
{
    if ((int)addr + len > DS1302_RAM_SIZE) return false;
    memcpy(ram + addr, buf, len);
    return true;
}

/* test hook: wipe RAM to simulate a fresh (unprogrammed) chip */
void fake_ram_wipe(void) { memset(ram, 0, sizeof ram); }
