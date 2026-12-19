/* power.c: the POWER key, the POWER LED, switching off. */
#ifndef POWER_H
#define POWER_H

#include <stdint.h>

void power_init(void);                  /* the key's input buffer */
int power_key(void);                    /* 1 while POWER is held */
void power_led(int on);                 /* steady on while a program runs */
/* the deep-standby registers as the start found them, read only (the
 * log's start reason, app/start_why.h): DSFR, the factor that woke the
 * chip (bit 10 POWER); DSSSR, the sources armed at the last switch-off */
uint16_t power_wake_factor(void);
uint16_t power_wake_sources(void);
/* Off as the stock firmware does it: waits for POWER to be let go, then the
 * LCD, the SD slot and the rails off, the CPU into deep standby. Only POWER
 * wakes it again, through the hook. Anything else (USB) the caller stops
 * first. */
void __attribute__((noreturn)) power_off(void);

#endif
