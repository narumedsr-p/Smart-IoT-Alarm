#pragma once

#include <stdint.h>

void wifimgr_init(void);
void wifimgr_tick(void);

bool wifimgr_is_connected(void);
bool wifimgr_has_valid_time(void);
uint32_t wifimgr_epoch(void);
