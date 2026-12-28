/* The country a station's call stands for, as a list shows it: its name
 * and a small flag. From the prefix alone (prefix.h, dxcc.h), so it is
 * where the call is from, not where the station is. Pure: no screen. */
#ifndef FLAGS_H
#define FLAGS_H

#include <stdint.h>

#define FLAG_W 16
#define FLAG_H 12

struct call_place {
    const char *name;           /* English, prefix_country's; the UK's countries by their own */
    int flag;                   /* for flag_draw */
    int sure;                   /* 0: the likely one (KH6ABC may live in Ohio) */
};

/* @call, its locator @grid or NULL: 1 and *@out; 0 not known */
int call_place(const char *call, const char *grid, struct call_place *out);
/* flag @n into @px, FLAG_W x FLAG_H, RGB565 */
void flag_draw(int n, uint16_t *px);

/* ---- the table (flags_tab.c, tools/mk_flags.py) ---- */
struct flag { uint16_t pal[16]; uint8_t px[FLAG_W * FLAG_H / 2]; };
struct flag_uk { uint16_t dxcc; uint8_t flag; const char *name; };
extern const struct flag flags[];
extern const struct flag_uk flag_uk[];
extern const uint8_t flag_of_place[];
extern const int flag_n, flag_n_places, flag_us, flag_n_uk;

#endif
