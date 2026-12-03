/* app.h -- application entry points called from the CubeMX main().
   Keeps generated main.c almost untouched: two calls, setup + loop. */
#ifndef APP_H
#define APP_H

void app_setup(void);   /* after peripherals init, before the loop */
void app_loop(void);    /* body of the superloop */

#endif /* APP_H */
