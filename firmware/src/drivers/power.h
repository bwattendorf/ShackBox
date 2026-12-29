/* power.c: the POWER key, the POWER LED, switching off. */
#ifndef POWER_H
#define POWER_H

#include <stdint.h>

void power_init(void);                  /* the key's input buffer */
int power_key(void);                    /* 1 while POWER is held */
void power_led(int on);                 /* steady on while a program runs */
/* the deep-standby registers as the start found them, read only (the
 * log's start reason, app/start_why.h): DSFR, the factor that woke the
 * chip (bit 10 POWER); DSSSR, the cancel sources left set (on the radio
 * none: something between the switch-off and here clears them,
 * docs/BOOT_USB.md) */
uint16_t power_wake_factor(void);
uint16_t power_wake_sources(void);
/* The radio's supply rails (PWRS, P7_15: the DSP/FPGA image flash, the
 * FPGA, the SHARC, the 1.8/1.2/1.0 V DC-DCs, docs/ic705/IO_MAP.md) on, as
 * the stock firmware raises them first after a power-on (BOARD.md). 1 if
 * they were off and are on from now (a cold start), 0 if already on (a
 * warm start: BOOT.BIN or the run before left them on). Fix 2026-12-19:
 * only lcd_on() raised them, after the DSP's start had read the flash. */
int power_rails_on(void);
/* 1 if the rails are on already (driven high), read only: a restart since the switch-on */
int power_rails_are_on(void);
/* how long ago this program switched them on, in ms; POWER_RAILS_LONG if
 * they were found on or have been on long enough not to count (no wrap) */
#define POWER_RAILS_LONG 0xFFFFFFFFu
uint32_t power_rails_on_ms(void);
/* 1 if this program found them off and switched them on (a cold start) */
int power_rails_were_off(void);
/* Off as the stock firmware does it: waits for POWER to be let go, then the
 * LCD, the SD slot and the rails off, the CPU into deep standby. Only POWER
 * wakes it again, through the hook. Anything else (USB) the caller stops
 * first. */
void __attribute__((noreturn)) power_off(void);
/* The two halves of it, for charging while off (charge_off.h): everything
 * dark but the CPU; then the CPU's deep standby, POWER alone waking it:
 * on the press, or with @on_release when a key held now is let go (the
 * chip then starts as after any press, by the hook) */
void power_dark(void);
void __attribute__((noreturn)) power_standby(int on_release);

#endif
