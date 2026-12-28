/* The FT8 page's VIEW (ft8_list.c): which of the decodes its list shows,
 * and in what order. Worked out without LVGL or the RTOS, for the host
 * tests (tests/test_ft8_list.c). It only chooses what is shown: nothing
 * here tunes, answers or keys. */
#ifndef FT8_LIST_H
#define FT8_LIST_H

#include <stdint.h>

enum ft8_sort { FT8_BY_TIME, FT8_BY_SNR, FT8_BY_KM, FT8_BY_HZ, FT8_BY_CALL, FT8_SORTS };
enum ft8_who { FT8_WHO_ALL, FT8_WHO_CQ, FT8_WHO_FREE, FT8_WHOS };   /* CQ; CQ or RR73/73 (about to be free) */
enum ft8_where { FT8_ANYWHERE, FT8_OTHER_DXCC, FT8_OTHER_CONT, FT8_WHERES };
#define FT8_SNR_STEPS 6                 /* ft8_list_snr's choices, 0 any */
#define FT8_KM_STEPS  6                 /* ft8_list_km's, 0 any */

struct ft8_opt { int sort, who, where, snr, km, worked, needed, plain; };
                                        /* worked 1: hidden; needed 1: those only; plain 1: no flag and country */

/* two saved bytes and back: 0, 0 (every file before them) the newest
 * first, all of them; a value out of range is its default */
void ft8_opt_read(const uint8_t b[2], struct ft8_opt *o);
void ft8_opt_write(const struct ft8_opt *o, uint8_t b[2]);
int ft8_list_snr(int step);             /* dB, the weakest shown; step 1.. */
int ft8_list_km(int step);              /* km, the nearest shown; step 1.. */
int ft8_opt_filters(const struct ft8_opt *o);   /* 1: some decodes may be hidden */

struct ft8_item {
    uint32_t num;                       /* the decode's number: higher is newer */
    int32_t km;                         /* -1 not known */
    int16_t snr;
    uint16_t hz;
    uint8_t cq, me, bye;                /* a CQ; our call in it; its last word RR73, RRR or 73 */
    uint8_t worked, needed;             /* 1 known to be */
    uint8_t dxcc, cont;                 /* 1 known to be another entity, another continent */
    char call[13];                      /* "" none */
};

/* @it[@n], any order, as the list shows it: moved in place, how many are
 * left at its front. What has our call in it is always shown. What is not
 * known never hides a decode, except a distance asked for. Sorted by
 * anything but time, a station is there once (its newest), those calling
 * us first; the same in the order: the newer first. *@of: how many there
 * were to show, a station once when sorted. */
int ft8_list(const struct ft8_opt *o, struct ft8_item *it, int n, int *of);

#endif
