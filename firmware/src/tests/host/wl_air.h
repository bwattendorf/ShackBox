/* The air of tests/test_wl_air.c: WINLINK.BIN's ARDOP (app/ardop.c,
 * ardop_tx.c, ardop_id.c on gen_tx.c and tx_guard.c, with the library's PC
 * build) keyed on a radio that is a buffer. Nothing transmits. */
#ifndef WL_AIR_H
#define WL_AIR_H

#include <stdint.h>

#define AIR_BLK 120                     /* 10 ms at 12 kHz */

void air_radio_init(const char *call);  /* Transmit ON, on a data frequency, ARDOP's bench lock opened as from the console */
void air_touch(void);                   /* the operator's touch, just now */
/* 10 ms of it: what the antenna hears in, what it sends out (silence when unkeyed) */
void air_radio_tick(const int16_t in[AIR_BLK], int16_t out[AIR_BLK]);
int air_keyed(void);
int air_longest_ms(void);               /* the longest key-down yet */
int air_session_limit(void);            /* tx_guard's 240-an-hour session on */

#endif
