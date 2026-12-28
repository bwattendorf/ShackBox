/* MAIN on the digital modes' pages, and their usual frequencies: see
 * kit_tune.h. The dial frequencies, from published lists (2026-12, the
 * sources in docs/MODE_TUNING.md); custom, not rules, and not the same all
 * over the world: where Region 1 differs on 40 m or 80 m, the Americas' is
 * first and Region 1's in the list too. None of them on FT8's or FT4's. */
#include "kit_radio.h"
#include "kit_tune.h"

#define N(a) (int)(sizeof(a) / sizeof((a)[0]))
#define SSB  (1u << KIT_USB | 1u << KIT_LSB)

static const struct kit_spot psk[] = {
    { 1838000, KIT_USB, 2 }, { 3580000, KIT_USB, 4 }, { 7070000, KIT_USB, 3 }, { 7040000, KIT_USB, 4 },
    { 10142000, KIT_USB, 2 }, { 14070000, KIT_USB, 3 }, { 18097000, KIT_USB, 3 }, { 21070000, KIT_USB, 3 },
    { 24920000, KIT_USB, 3 }, { 28120000, KIT_USB, 4 }, { 50290000, KIT_USB, 3 },
};
static const struct kit_spot rtty[] = {
    { 3590000, KIT_RTTY, 10 }, { 7085000, KIT_RTTY, 14 }, { 7043000, KIT_RTTY, 4 }, { 10142000, KIT_RTTY, 5 },
    { 14083000, KIT_RTTY, 16 }, { 18105000, KIT_RTTY, 4 }, { 21083000, KIT_RTTY, 16 }, { 24925000, KIT_RTTY, 4 },
    { 28083000, KIT_RTTY, 16 },
};
/* the dial for a signal 1500 Hz up: the page's centre */
static const struct kit_spot olivia[] = {
    { 1825500, KIT_USB, 2 }, { 3581500, KIT_USB, 3 }, { 7071500, KIT_USB, 2 }, { 7038500, KIT_USB, 3 },
    { 10141500, KIT_USB, 2 }, { 14071500, KIT_USB, 2 }, { 18097500, KIT_USB, 2 }, { 21071500, KIT_USB, 2 },
    { 24921500, KIT_USB, 3 }, { 28121500, KIT_USB, 3 },
};
/* the Feld Hell Club's */
static const struct kit_spot hell[] = {
    { 1843000, KIT_USB, 1 }, { 3580000, KIT_USB, 6 }, { 7084000, KIT_USB, 6 }, { 7043000, KIT_USB, 4 },
    { 10142000, KIT_USB, 2 }, { 14063000, KIT_USB, 6 }, { 18098000, KIT_USB, 2 }, { 21063000, KIT_USB, 6 },
    { 24924000, KIT_USB, 2 }, { 28063000, KIT_USB, 6 }, { 50286000, KIT_USB, 3 },
};
static const struct kit_spot sstv[] = {
    { 3845000, KIT_LSB, 5 }, { 3730000, KIT_LSB, 5 }, { 7171000, KIT_LSB, 5 }, { 7165000, KIT_LSB, 5 },
    { 14230000, KIT_USB, 6 }, { 21340000, KIT_USB, 5 }, { 28680000, KIT_USB, 5 },
};

const struct kit_tune kit_tune_psk = { psk, N(psk), 10, SSB }, kit_tune_rtty = { rtty, N(rtty), 10, SSB | 1u << KIT_RTTY },
    kit_tune_olivia = { olivia, N(olivia), 10, 1u << KIT_USB }, kit_tune_hell = { hell, N(hell), 10, SSB },
    kit_tune_sstv = { sstv, N(sstv), 10, SSB | 1u << KIT_FM }, kit_tune_knob = { 0, 0, 10, 0 };

int kit_tune_band(uint32_t hz)
{
    static const struct { uint32_t lo, hi; int m; } band[] = {
        { 1800000, 2000000, 160 }, { 3500000, 4000000, 80 }, { 7000000, 7300000, 40 }, { 10100000, 10150000, 30 },
        { 14000000, 14350000, 20 }, { 18068000, 18168000, 17 }, { 21000000, 21450000, 15 },
        { 24890000, 24990000, 12 }, { 28000000, 29700000, 10 }, { 50000000, 54000000, 6 },
    };

    for (int i = 0; i < N(band); i++)
        if (hz >= band[i].lo && hz <= band[i].hi)
            return band[i].m;
    return 0;
}

int kit_tune_open(const struct kit_tune *t, uint32_t hz, int mode, uint32_t *to_hz, int *to_mode)
{
    int m = kit_tune_band(hz), usable = mode >= 0 && mode < 32 && (t->modes >> mode & 1);
    const struct kit_spot *first = 0;

    for (int i = 0; m && i < t->n; i++) {
        const struct kit_spot *s = &t->spots[i];

        if (kit_tune_band(s->hz) != m)
            continue;
        if (!first)
            first = s;
        if (hz + 3000 >= s->hz && hz <= s->hz + s->up * 1000u) {
            *to_hz = hz;                /* among them already: only the mode, if the page can not use it */
            *to_mode = s->mode;
            return !usable;
        }
    }
    if (!first || (first->mode == KIT_RTTY && mode == KIT_RTTY))
        return 0;
    *to_hz = first->hz;
    *to_mode = first->mode;
    return 1;
}

int32_t kit_tune_turn(struct kit_spin *s, int steps, uint32_t now, int step)
{
    int n = steps < 0 ? -steps : steps, way = steps < 0 ? -1 : 1;
    uint32_t dt = now - s->at;

    if (!steps)
        return 0;
    if (dt > 300 || way != s->way)
        s->rate = 0;                    /* a new turn, or the other way: slowly */
    else
        s->rate = (s->rate * 3 + n * 1000 / (int)(dt < 10 ? 10 : dt)) / 4;    /* steps a second */
    s->at = now;
    s->way = way;
    return (int32_t)steps * step * (s->rate > 120 ? 20 : s->rate > 60 ? 10 : s->rate > 30 ? 5 : 1);
}
