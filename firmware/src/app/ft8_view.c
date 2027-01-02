/* The FT8 page's pure parts: see ft8_view.h */
#include "ft8_view.h"
#include "../ui/lanes.h"

void ft8_bar(int32_t utc_ms, int rx_state, int on_air, int width, struct ft8_bar *out)
{
    ft8_bar_ms(utc_ms, FT8_SLOT_MS, rx_state, on_air, width, out);
}

void ft8_bar_ms(int32_t utc_ms, int slot_ms, int rx_state, int on_air, int width, struct ft8_bar *out)
{
    int32_t into;

    if (utc_ms < 0) {
        out->parity = -1;
        out->fill = 0;
        out->left_s = 0;
        out->colour = on_air ? FT8_BAR_TX : FT8_BAR_WAIT;
        return;
    }
    into = utc_ms % slot_ms;
    out->parity = (int)((uint32_t)utc_ms / (uint32_t)slot_ms & 1u);
    out->fill = (int)(into * width / slot_ms);
    out->left_s = (int)((slot_ms - into + 999) / 1000);
    out->colour = on_air ? FT8_BAR_TX
                : rx_state == FT8_RX_LISTENING ? FT8_BAR_RX
                : rx_state == FT8_RX_DECODING ? FT8_BAR_DECODE
                : FT8_BAR_WAIT;
}

/* the FT8 frequencies, one a band */
static const uint32_t ft8_hz[] = {
    1840000, 3573000, 7074000, 10136000, 14074000, 18100000, 21074000,
    24915000, 28074000, 50313000, 144174000,
};
/* FT4's (no 160 m): the list asked for, NOT checked against a published
 * table (WSJT-X's guide has none; its 2019 FT4 paper gave 3.595, 7.090 and
 * 14.140 for the first, experimental FT4) */
static const uint32_t ft4_hz[] = {
    3575000, 7047500, 10140000, 14080000, 18104000, 21140000,
    24919000, 28180000, 50318000, 144170000,
};

/* JT65A's (HF and 6 m): the usual WSJT-X dials, from memory, NOT checked
 * against a published table (WSJT-X's guide has none) */
static const uint32_t jt65_hz[] = {
    1838000, 3570000, 7076000, 10138000, 14076000, 18102000, 21076000,
    24917000, 28076000, 50310000,
};

const uint32_t *ft8_dials(int mode, int *n)
{
    if (mode == FT8_M_JT65) {
        *n = (int)(sizeof jt65_hz / sizeof jt65_hz[0]);
        return jt65_hz;
    }
    *n = mode == FT8_M_FT4 ? (int)(sizeof ft4_hz / sizeof ft4_hz[0]) : (int)(sizeof ft8_hz / sizeof ft8_hz[0]);
    return mode == FT8_M_FT4 ? ft4_hz : ft8_hz;
}

int ft8_is_dial(uint32_t hz, int mode)
{
    int n;
    const uint32_t *t = ft8_dials(mode, &n);

    for (int i = 0; i < n; i++)
        if (t[i] == hz)
            return 1;
    return mode == FT8_M_FT8 && hz == FT8_60M_HZ;
}

/* @a and @b the same text */
static int same(const char *a, const char *b)
{
    while (*a && *a == *b)
        a++, b++;
    return *a == *b;
}

int ft8_kind(const char *text, const char *mycall)
{
    char w[16];

    if (mycall[0])
        for (int n = 0; ft8_word(text, n, w, sizeof w); n++) {
            const char *c = w;
            int len = 0;

            while (w[len])
                len++;
            if (w[0] == '<' && len > 2 && w[len - 1] == '>') {
                w[len - 1] = 0;         /* <N0CALL>: the call in it */
                c = w + 1;
            }
            if (same(c, mycall))
                return FT8_ME;
        }
    return ft8_word(text, 0, w, sizeof w) && same(w, "CQ") ? FT8_CQ : FT8_PLAIN;
}

int ft8_msg_grid(const char *text, char *grid)
{
    char w[16];
    int n = 0;

    while (ft8_word(text, n, w, sizeof w))
        n++;
    if (n < 3 || !ft8_word(text, n - 1, w, sizeof w))
        return -1;                      /* "CALL GRID" alone is not one of FT8's */
    if (w[0] < 'A' || w[0] > 'R' || w[1] < 'A' || w[1] > 'R' || w[2] < '0' || w[2] > '9' ||
        w[3] < '0' || w[3] > '9' || w[4] || same(w, "RR73"))
        return -1;                      /* RR73 is a square in the Arctic, never sent as one */
    for (int i = 0; i < 5; i++)
        grid[i] = w[i];
    return 0;
}

void ft8_rest(const char *text, const char *call, int grid, char *out, int size)
{
    char w[16], g[5];
    int n, skip = -1, at = 0, end;

    for (n = 0; ft8_word(text, n, w, sizeof w); n++)
        if (call[0] && same(w, call))
            skip = n;                   /* who it is to comes first */
    end = !grid && !ft8_msg_grid(text, g) ? n - 1 : n;
    out[0] = 0;
    for (int i = 0; i < end && ft8_word(text, i, w, sizeof w); i++) {
        int len = 0;

        if (i == skip)
            continue;
        while (w[len])
            len++;
        if (at + !!at + len >= size)
            return;
        if (at)
            out[at++] = ' ';
        for (int k = 0; k < len; k++)
            out[at++] = w[k];
        out[at] = 0;
    }
}

int ft8_hz_x(int hz, int width)
{
    int x = hz * width / FT8_WF_HZ;

    return x < 0 ? 0 : x > width - 1 ? width - 1 : x;
}

void ft8_bracket(int hz, int width, int edge, int *x, int *w)
{
    int x0 = hz * width / FT8_WF_HZ, x1 = (hz + FT8_SIG_HZ) * width / FT8_WF_HZ;

    if (x1 - x0 < 2)                    /* a narrow waterfall: still a gap inside */
        x1 = x0 + 2;
    x0 -= edge;
    x1 += edge;
    if (x1 - x0 > width) {
        x0 = 0;
        x1 = width;
    }
    if (x0 < 0) {
        x1 -= x0;
        x0 = 0;
    }
    if (x1 > width) {
        x0 -= x1 - width;
        x1 = width;
    }
    *x = x0;
    *w = x1 - x0;
}

int ft8_labels(int n, const int *cx, const int *w, const int *rank, int width, int lanes, int gap,
               int *x, int *lane)
{
    return ui_lanes(n, cx, w, rank, width, lanes, gap, x, lane);
}

int ft8_label_rank(int picked, int kind, int age)
{
    int class = picked ? 3 : kind == FT8_ME ? 2 : kind == FT8_CQ ? 1 : 0;

    if (age < 0)
        age = 0;
    if (age > 999)
        age = 999;
    return class * 1000 - age;
}

int ft8_label_at(int n, const int *x, const int *w, const int *lane, int lane_h, int slop, int px, int py)
{
    int best = -1, best_d = 0;

    for (int i = 0; i < n; i++) {
        int d;

        if (lane[i] < 0 || py < lane[i] * lane_h || py >= (lane[i] + 1) * lane_h ||
            px < x[i] - slop || px >= x[i] + w[i] + slop)
            continue;
        d = 2 * px - (2 * x[i] + w[i]);     /* twice the distance from its middle */
        d = d < 0 ? -d : d;
        if (best < 0 || d < best_d) {
            best = i;
            best_d = d;
        }
    }
    return best;
}

int ft8_recent(uint32_t slot_s, int mode, int32_t utc_ms, int slots)
{
    uint32_t day = 86400000u, slot = (uint32_t)ft8_mode_slot_ms(mode), age;

    if (utc_ms < 0 || slot_s >= 86400u)
        return 0;
    age = ((uint32_t)utc_ms + day - slot_s * 1000u) % day;     /* since the slot began */
    return age < (uint32_t)(slots + 1) * slot;
}

int ft8_marks(const struct ft8_line *l, int n, int usb, uint32_t dial_hz, int32_t utc_ms, const char *me,
              struct ft8_mark *out, int max)
{
    int k = 0;

    if (!usb || !dial_hz)
        return 0;
    for (int i = 0; i < n && k < max; i++) {
        struct ft8_mark *m = &out[k];
        int dup = 0;

        if (l[i].dial_hz != dial_hz || !ft8_is_dial(dial_hz, l[i].mode) ||
            !ft8_recent(l[i].slot_s, l[i].mode, utc_ms, FT8_MARK_SLOTS) ||
            ft8_sender(l[i].text, m->call, sizeof m->call))
            continue;
        for (int j = 0; j < k && !dup; j++)
            dup = same(out[j].call, m->call);
        if (dup)
            continue;                   /* heard again later: its newest kept */
        m->hz = dial_hz + l[i].hz + FT8_SIG_HZ / 2;
        m->kind = ft8_kind(l[i].text, me);
        m->rank = ft8_label_rank(0, m->kind, i);
        k++;
    }
    return k;
}
