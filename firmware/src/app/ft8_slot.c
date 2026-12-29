/* FT8 slots: see ft8_slot.h */
#include <string.h>
#include "ft8_slot.h"

#define DAY_MS 86400000

int32_t ft8_utc_ms(int hh, int mm, int ss, uint32_t rmc_ms, uint32_t now_ms)
{
    uint32_t age = now_ms - rmc_ms;

    if (hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60 || age > 3000)
        return -1;
    return (int32_t)(((uint32_t)((hh * 60 + mm) * 60 + ss) * 1000u + age) % DAY_MS);
}

int ft8_slot_late_in(int32_t utc_ms, int slot_ms)
{
    int into;

    if (utc_ms < 0 || slot_ms <= FT8_LATE_MS)
        return -1;
    into = utc_ms % slot_ms;
    return into <= FT8_LATE_MS ? into : -1;
}

int ft8_slot_late(int32_t utc_ms)
{
    return ft8_slot_late_in(utc_ms, FT8_SLOT_MS);
}

uint32_t ft8_slot_next(uint32_t start_ms, int slot_ms)
{
    return (start_ms + (uint32_t)slot_ms) % DAY_MS;
}

int ft8_mode_slot_ms(int mode)
{
    return mode == FT8_M_FT4 ? FT4_SLOT_MS : mode == FT8_M_JT65 ? JT65_SLOT_MS : FT8_SLOT_MS;
}

int32_t ft8_slot_over(int32_t utc_ms, uint32_t start_ms, int slot_ms)
{
    uint32_t gone;

    if (utc_ms < 0 || slot_ms <= 0)
        return -1;
    gone = ((uint32_t)utc_ms + DAY_MS - start_ms % DAY_MS) % DAY_MS;
    if (gone < (uint32_t)slot_ms || gone > DAY_MS / 2)  /* (the clock put back a little: before its start) */
        return -1;
    return (int32_t)(gone - (uint32_t)slot_ms);
}

uint32_t ft8_slot_first(uint32_t w, int late_ms, uint32_t rate)
{
    return w - (uint32_t)late_ms * (rate / 1000u);
}

uint32_t ft8_slot_steer(uint32_t counted, uint32_t by_clock, uint32_t rate, int *held)
{
    int per_ms = (int)(rate / 1000u);
    int d = (int32_t)(counted - by_clock) / per_ms, was = *held;

    *held = 0;
    if ((d < FT8_DRIFT_MS && d > -FT8_DRIFT_MS) || d > FT8_DRIFT_MAX_MS || d < -FT8_DRIFT_MAX_MS)
        return counted;
    if (was == 0 || (was > 0) != (d > 0)) {
        *held = d;
        return counted;
    }
    if (d > 0 ? was < d : was > d)
        d = was;
    return counted - (uint32_t)(d * per_ms);
}

int ft8_word(const char *t, int n, char *w, int size)
{
    int len = 0;

    for (;;) {
        while (*t == ' ')
            t++;
        if (!*t)
            return 0;
        if (n-- == 0)
            break;
        while (*t && *t != ' ')
            t++;
    }
    while (*t && *t != ' ' && len < size - 1)
        w[len++] = *t++;
    w[len] = 0;
    return len;
}

/* a callsign: letters and digits, a digit in it, and a '/' allowed */
static int is_call(const char *w)
{
    int digit = 0, letter = 0;

    if (w[0] == '<')
        return 0;
    for (; *w; w++) {
        if (*w >= '0' && *w <= '9')
            digit = 1;
        else if ((*w >= 'A' && *w <= 'Z') || *w == '/')
            letter = 1;
        else
            return 0;
    }
    return digit && letter;
}

int ft8_sender(const char *text, char *call, int size)
{
    char w[16];
    int n = 1;

    if (!ft8_word(text, 0, w, sizeof w))
        return -1;
    if (w[0] == 'C' && w[1] == 'Q' && !w[2]) {
        if (!ft8_word(text, 1, w, sizeof w))
            return -1;
        if (!is_call(w))                /* CQ DX, CQ POTA, CQ 123: the call after */
            n = 2;
        else
            n = 1;
    }
    if (!ft8_word(text, n, w, sizeof w) || !is_call(w))
        return -1;
    if ((int)strlen(w) >= size)
        return -1;
    strcpy(call, w);
    return 0;
}

void ft8_lines_put(struct ft8_lines *l, const struct ft8_line *x)
{
    l->line[l->seq % FT8_LINES] = *x;
    l->seq++;
}

int ft8_lines_get(const struct ft8_lines *l, uint32_t i, struct ft8_line *out)
{
    if (i >= l->seq || l->seq - i > FT8_LINES)
        return -1;
    *out = l->line[i % FT8_LINES];
    return 0;
}

#define PACE_LATE_MS 200                /* less than this: on time */
int ft8_decode_paced(int slot_ms, int behind_ms, int *until)
{
    int lo = slot_ms / 3, hi = slot_ms * 2 / 3;

    if (*until <= 0)
        *until = slot_ms / 2;
    else
        *until += behind_ms > PACE_LATE_MS ? -behind_ms : slot_ms / 60;
    *until = *until < lo ? lo : *until > hi ? hi : *until;
    return ft8_decode_ms(*until * 3 / 2, behind_ms);
}

int ft8_decode_ms(int slot_ms, int behind_ms)
{
    int left = slot_ms * 2 / 3 - (behind_ms > 0 ? behind_ms : 0);

    return left > 0 ? left : 0;
}
