/* FM/DV repeater duplex: see duplex.h. No hardware here; radio.c keys. */
#include <stdint.h>
#include "FreeRTOS.h"
#include "task.h"
#include "duplex.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"

static const char *const dir_names[DUP_N] = { "SIMPLEX", "DUP-", "DUP+" };

const char *duplex_name(int dir)
{
    return dir >= 0 && dir < DUP_N ? dir_names[dir] : "?";
}

/* same letters, any case */
static int same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++) {
        char x = *a >= 'A' && *a <= 'Z' ? (char)(*a + 32) : *a;
        char y = *b >= 'A' && *b <= 'Z' ? (char)(*b + 32) : *b;

        if (x != y)
            return 0;
    }
    return *a == *b;
}

int duplex_of_name(const char *name)
{
    static const struct { const char *name; int dir; } names[] = {
        { "simplex", DUP_SIMPLEX }, { "simp", DUP_SIMPLEX }, { "off", DUP_SIMPLEX },
        { "-", DUP_MINUS }, { "dup-", DUP_MINUS }, { "minus", DUP_MINUS },
        { "+", DUP_PLUS }, { "dup+", DUP_PLUS }, { "plus", DUP_PLUS },
    };

    if (!name)
        return -1;
    for (unsigned i = 0; i < sizeof names / sizeof names[0]; i++)
        if (same(name, names[i].name))
            return names[i].dir;
    return -1;
}

/* the repeater bands, edges inside; each region's plan lies within these
 * (tx_guard holds the transmit frequency to the plan in force) */
static const struct {
    uint32_t lo, hi;
    uint32_t def, max;                  /* the default offset (ARRL), the most */
    const char *name;
} dup_bands[DUP_BANDS] = {
    [DUP_BAND_10M]  = {  28000000u,  29700000u,  100000u,  1700000u, "10 m" },
    [DUP_BAND_6M]   = {  50000000u,  54000000u, 1000000u,  4000000u, "6 m" },
    [DUP_BAND_2M]   = { 144000000u, 148000000u,  600000u,  4000000u, "2 m" },
    [DUP_BAND_70CM] = { 420000000u, 450000000u, 5000000u, 10000000u, "70 cm" },
};

int duplex_band(uint32_t hz)
{
    for (int b = 0; b < DUP_BANDS; b++)
        if (hz >= dup_bands[b].lo && hz <= dup_bands[b].hi)
            return b;
    return -1;
}

static int band_ok(int band)
{
    return band >= 0 && band < DUP_BANDS;
}

const char *duplex_band_name(int band)
{
    return band_ok(band) ? dup_bands[band].name : "?";
}

uint32_t duplex_offset_default(int band)
{
    return band_ok(band) ? dup_bands[band].def : 0;
}

uint32_t duplex_offset_max(int band)
{
    return band_ok(band) ? dup_bands[band].max : 0;
}

/* the operator's settings: one word each, any task. DUP_HAND: SIMPLEX
 * chosen by the operator, not left so by a pick or never set: on a code
 * plug channel, talk around (its own shift off until the next pick) */
#define DUP_HAND (-1)
static volatile int dir_set = DUP_SIMPLEX;
static volatile int auto_set = DUP_AUTO_DEFAULT;
static volatile uint32_t offset_set[DUP_BANDS];        /* Hz; 0 the band's default */

static volatile uint32_t once_at, once_off;            /* duplex_once: 0 Hz, none */

static void dir_put(int d)
{
    dir_set = d;
    tx_guard_cp_around(d == DUP_HAND);
}

void duplex_set(int dir)
{
    dir_put(dir == DUP_MINUS || dir == DUP_PLUS ? dir : DUP_HAND);
}

void duplex_clear(void)
{
    dir_put(DUP_SIMPLEX);
}

int duplex_by_hand(void)
{
    return dir_set == DUP_HAND;
}

int duplex_get(void)
{
    int d = dir_set;

    return d == DUP_HAND ? DUP_SIMPLEX : d;
}

static int offset_valid(int band, uint32_t hz)
{
    return hz >= DUP_OFFSET_STEP && hz % DUP_OFFSET_STEP == 0 && hz <= dup_bands[band].max;
}

int duplex_set_offset(int band, uint32_t hz)
{
    if (!band_ok(band) || (hz && !offset_valid(band, hz)))
        return -1;
    offset_set[band] = hz;
    if (duplex_band(once_at) == band)
        once_off = 0;                   /* the newest word counts */
    return 0;
}

int duplex_once(uint32_t hz, uint32_t off)
{
    int b = duplex_band(hz);

    if (off && (b < 0 || !offset_valid(b, off)))
        return -1;
    once_off = 0;                       /* never the new one with the old frequency */
    once_at = hz;
    once_off = off;
    return 0;
}

/* a code plug channel's direction */
static int channel_dir(const struct tx_guard_cp_ch *c)
{
    return c->tx_hz == c->hz ? DUP_SIMPLEX : c->tx_hz < c->hz ? DUP_MINUS : DUP_PLUS;
}

uint32_t duplex_offset_at(uint32_t hz)
{
    struct tx_guard_cp_ch c;
    int dir = tx_guard_cp_at(hz, &c) ? channel_dir(&c) : DUP_SIMPLEX, set = duplex_get();

    /* the channel's, unless another direction was set by hand */
    if (dir != DUP_SIMPLEX && (set == DUP_SIMPLEX || set == dir))
        return dir == DUP_MINUS ? c.hz - c.tx_hz : c.tx_hz - c.hz;
    if (once_off && hz == once_at)
        return once_off;
    return duplex_offset(duplex_band(hz));
}

uint32_t duplex_offset(int band)
{
    uint32_t hz;

    if (!band_ok(band))
        return 0;
    hz = offset_set[band];
    return hz ? hz : dup_bands[band].def;
}

void duplex_set_auto(int how)
{
    auto_set = how == DUP_AUTO_OFF || how == DUP_AUTO_ON ? how : DUP_AUTO_DEFAULT;
}

int duplex_auto_setting(void)
{
    return auto_set;
}

int duplex_auto_on(void)
{
    int how = auto_set;

    return how == DUP_AUTO_ON || (how == DUP_AUTO_DEFAULT && tx_guard_region() == TXG_REGION_US);
}

/* the ARRL's 2 m and 70 cm repeater output ranges, [lo, hi) */
const struct duplex_range duplex_auto_us[] = {
    { 145100000u, 145500000u, DUP_MINUS },
    { 146000000u, 146400000u, DUP_PLUS },
    { 146600000u, 147000000u, DUP_MINUS },
    { 147000000u, 147400000u, DUP_PLUS },
    { 442000000u, 445000000u, DUP_PLUS },
    { 447000000u, 450000000u, DUP_MINUS },
};
const int duplex_n_auto_us = sizeof duplex_auto_us / sizeof duplex_auto_us[0];

int duplex_auto_dir(uint32_t hz, int region)
{
    if (region != TXG_REGION_US)
        return DUP_SIMPLEX;             /* no other region's table yet */
    for (int i = 0; i < duplex_n_auto_us; i++)
        if (hz >= duplex_auto_us[i].lo && hz < duplex_auto_us[i].hi)
            return duplex_auto_us[i].dir;
    return DUP_SIMPLEX;
}

int duplex_mode_ok(int mode)
{
    return mode == RADIO_FM || RADIO_MODE_DV(mode);
}

int duplex_src_ok(int src)
{
    switch (src) {
    case TXG_SRC_MIC:                   /* the operator's voice */
    case TXG_SRC_BT:
    case TXG_SRC_VOX:                   /* VOX (#118): the operator's voice at the mic */
    case TXG_SRC_ASKED:                 /* the console's "tx on" (the bench check) */
    case TXG_SRC_WEB:
    case TXG_SRC_VMEM:                  /* a voice memory, sent by a press */
    case TXG_SRC_DTMF:                  /* DTMF: a repeater's controls */
    case TXG_SRC_DVMEM:                 /* D-STAR, through a repeater */
    case TXG_SRC_DVREPLY:
    case TXG_SRC_DVPIC:
        return 1;
    default:                            /* data, automatic, CW, the hotspot: simplex */
        return 0;
    }
}

int duplex_dir_at(int mode, uint32_t hz, int *from_auto)
{
    struct tx_guard_cp_ch c;
    int dir = dir_set, a = 0, on = tx_guard_cp_at(hz, &c);

    if (on && c.mode != mode)
        on = 0;                         /* another mode than the channel's: none of its shift */
    if (!duplex_mode_ok(mode) && dir != DUP_HAND)
        dir = DUP_SIMPLEX;
    if (on && dir == DUP_SIMPLEX) {
        dir = channel_dir(&c);          /* a code plug channel's own, whatever the band */
    } else if (!duplex_mode_ok(mode) || duplex_band(hz) < 0) {
        dir = DUP_SIMPLEX;
    } else if (dir != DUP_MINUS && dir != DUP_PLUS) {
        dir = DUP_SIMPLEX;
        if (mode == RADIO_FM && duplex_auto_on() && !on) {     /* on a channel: none */
            dir = duplex_auto_dir(hz, tx_guard_region());
            a = dir != DUP_SIMPLEX;
        }
    }
    if (from_auto)
        *from_auto = a;
    return dir;
}

void duplex_plan(int src, int mode, uint32_t shown, uint32_t rx_hz, struct duplex_tx *t)
{
    int a = 0, dir = duplex_src_ok(src) ? duplex_dir_at(mode, shown, &a) : DUP_SIMPLEX;
    uint32_t off = dir == DUP_SIMPLEX ? 0 : duplex_offset_at(shown);

    t->rx_hz = rx_hz;
    t->tx_hz = shown;
    t->dir = DUP_SIMPLEX;
    t->offset = 0;
    t->from_auto = 0;
    t->ok = 1;
    if (dir == DUP_SIMPLEX)
        return;
    t->dir = dir;
    t->offset = off;
    t->from_auto = a;
    if (dir == DUP_MINUS ? shown < off : shown > 0xFFFFFFFFu - off) {
        t->ok = 0;                      /* would wrap: nothing transmits */
        return;
    }
    t->tx_hz = dir == DUP_MINUS ? shown - off : shown + off;
}

int duplex_reverse(int mode, uint32_t hz, uint32_t *to, int *dir)
{
    int d = duplex_dir_at(mode, hz, 0);
    struct tx_guard_cp_ch c;
    uint32_t off;

    if (d == DUP_SIMPLEX || tx_guard_cp_at(hz, &c))
        return -1;                      /* on a code plug channel: tuning leaves it (XFC held listens there) */
    off = duplex_offset_at(hz);
    if (d == DUP_MINUS ? hz < off : hz > 0xFFFFFFFFu - off)
        return -1;
    hz = d == DUP_MINUS ? hz - off : hz + off;
    if (duplex_band(hz) < 0)
        return -1;                      /* the input outside the band */
    *to = hz;
    *dir = d == DUP_MINUS ? DUP_PLUS : DUP_MINUS;
    return 0;
}

void duplex_set_reverse(int mode, uint32_t to, int dir)
{
    int own = mode == RADIO_FM && duplex_auto_on() ? duplex_auto_dir(to, tx_guard_region()) : DUP_SIMPLEX;
    uint32_t off = once_off, at = once_at;

    if (off && to == (dir == DUP_PLUS ? at - off : at + off))
        once_at = to;                   /* its other side: the way back is the same shift */
    if (dir == own)
        duplex_clear();
    else
        duplex_set(dir);
}

uint8_t duplex_dir_saved(void)
{
    int d = dir_set;

    return d == DUP_MINUS ? DUP_SAVED_MINUS : d == DUP_PLUS ? DUP_SAVED_PLUS : 0;
}

void duplex_store_dir(struct settings *s)
{
    s->dup_dir = duplex_dir_saved();
}

void duplex_load_dir(uint8_t saved)
{
    dir_put(saved == DUP_SAVED_MINUS ? DUP_MINUS : saved == DUP_SAVED_PLUS ? DUP_PLUS : DUP_SIMPLEX);
}

void duplex_load(const struct settings *s)
{
    once_off = 0;
    duplex_load_dir(s->dup_dir);
    duplex_set_auto(s->dup_auto == DUP_AUTO_SAVED_OFF ? DUP_AUTO_OFF :
                    s->dup_auto == DUP_AUTO_SAVED_ON ? DUP_AUTO_ON : DUP_AUTO_DEFAULT);
    for (int b = 0; b < DUP_BANDS; b++) {
        uint32_t hz = (uint32_t)s->dup_offset_khz[b] * 1000u;

        offset_set[b] = offset_valid(b, hz) ? hz : 0;
    }
}

void duplex_store(struct settings *s)
{
    int a = auto_set;

    duplex_store_dir(s);
    s->dup_auto = (uint8_t)(a == DUP_AUTO_OFF ? DUP_AUTO_SAVED_OFF : a == DUP_AUTO_ON ? DUP_AUTO_SAVED_ON : 0);
    for (int b = 0; b < DUP_BANDS; b++)
        s->dup_offset_khz[b] = (uint16_t)(offset_set[b] / 1000u);
    s->pad886[0] = s->pad886[1] = 0;
}

void duplex_init(void)
{
    once_off = 0;
    dir_set = DUP_SIMPLEX;
    auto_set = DUP_AUTO_DEFAULT;
    for (int b = 0; b < DUP_BANDS; b++)
        offset_set[b] = 0;
}

/* a band by its console name: "10m", "6m", "2m", "70cm" (any case) */
static int band_of_word(const char *w)
{
    static const char *const words[DUP_BANDS] = {
        [DUP_BAND_10M] = "10m", [DUP_BAND_6M] = "6m", [DUP_BAND_2M] = "2m", [DUP_BAND_70CM] = "70cm",
    };

    for (int b = 0; b < DUP_BANDS; b++)
        if (same(w, words[b]))
            return b;
    return -1;
}

/* whole kHz, digits only, at most 99999: -1 anything else */
static long khz_of_word(const char *w)
{
    long v = 0;
    int n = 0;

    for (; *w; w++, n++) {
        if (*w < '0' || *w > '9' || n >= 5)
            return -1;
        v = v * 10 + (*w - '0');
    }
    return n ? v : -1;
}

int duplex_cmd(int argc, char **argv)
{
    int d;

    if (argc == 0)
        return DUP_CMD_SHOW;
    if (same(argv[0], "offset")) {
        int b;
        long khz;

        if (argc != 3)
            return DUP_CMD_USAGE;
        b = band_of_word(argv[1]);
        khz = khz_of_word(argv[2]);
        if (b < 0 || khz < 0 || duplex_set_offset(b, (uint32_t)khz * DUP_OFFSET_STEP) < 0)
            return DUP_CMD_REFUSED;
        return DUP_CMD_SET;
    }
    if (same(argv[0], "auto")) {
        if (argc != 2)
            return DUP_CMD_USAGE;
        if (same(argv[1], "on"))
            duplex_set_auto(DUP_AUTO_ON);
        else if (same(argv[1], "off"))
            duplex_set_auto(DUP_AUTO_OFF);
        else if (same(argv[1], "default"))
            duplex_set_auto(DUP_AUTO_DEFAULT);
        else
            return DUP_CMD_USAGE;
        return DUP_CMD_SET;
    }
    d = duplex_of_name(argv[0]);
    if (d < 0 || argc != 1)
        return DUP_CMD_USAGE;
    duplex_set(d);
    return DUP_CMD_SET;
}
