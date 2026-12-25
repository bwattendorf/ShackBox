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

/* the operator's settings: one word each, any task */
static volatile int dir_set = DUP_SIMPLEX;
static volatile int auto_set = DUP_AUTO_DEFAULT;
static volatile uint32_t offset_set[DUP_BANDS];        /* Hz; 0 the band's default */
/* a code plug channel's own frequencies (duplex_set_channel): 0, 0 none */
static volatile uint32_t ch_hz, ch_tx;

void duplex_set(int dir)
{
    dir_set = dir == DUP_MINUS || dir == DUP_PLUS ? dir : DUP_SIMPLEX;
}

int duplex_get(void)
{
    return dir_set;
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
    if (ch_hz && duplex_band(ch_hz) == band)
        ch_tx = ch_hz;                  /* set by hand since: it holds on the channel too */
    return 0;
}

int duplex_set_channel(uint32_t hz, uint32_t tx_hz)
{
    uint32_t d = tx_hz > hz ? tx_hz - hz : hz - tx_hz;
    int band = duplex_band(hz);

    if (!hz)
        tx_hz = 0;
    else if (d && (!band_ok(band) || !offset_valid(band, d)))
        return -1;
    taskENTER_CRITICAL();
    ch_hz = hz;
    ch_tx = tx_hz;
    taskEXIT_CRITICAL();
    return 0;
}

uint32_t duplex_offset_at(uint32_t hz)
{
    uint32_t rx, tx;

    taskENTER_CRITICAL();
    rx = ch_hz;
    tx = ch_tx;
    taskEXIT_CRITICAL();
    /* on the channel, or on its input after REV (the direction back) */
    if (rx && tx != rx && (hz == rx || (hz == tx && dir_set == (tx < rx ? DUP_PLUS : DUP_MINUS))))
        return tx < rx ? rx - tx : tx - rx;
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
    if (ch_hz == ch_tx)
        ch_hz = 0;                      /* set by hand since: it holds on a simplex channel too */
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
        return 1;
    default:                            /* data, automatic, CW, the hotspot: simplex */
        return 0;
    }
}

int duplex_dir_at(int mode, uint32_t hz, int *from_auto)
{
    int dir = dir_set, a = 0;

    if (!duplex_mode_ok(mode) || duplex_band(hz) < 0) {
        dir = DUP_SIMPLEX;
    } else if (dir != DUP_MINUS && dir != DUP_PLUS) {
        dir = DUP_SIMPLEX;
        if (mode == RADIO_FM && duplex_auto_on() && !(ch_hz && hz == ch_hz)) {   /* a channel's own: none */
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
    uint32_t off;

    if (d == DUP_SIMPLEX)
        return -1;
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

void duplex_load(const struct settings *s)
{
    duplex_set(s->dup_dir == DUP_SAVED_MINUS ? DUP_MINUS : s->dup_dir == DUP_SAVED_PLUS ? DUP_PLUS : DUP_SIMPLEX);
    duplex_set_auto(s->dup_auto == DUP_AUTO_SAVED_OFF ? DUP_AUTO_OFF :
                    s->dup_auto == DUP_AUTO_SAVED_ON ? DUP_AUTO_ON : DUP_AUTO_DEFAULT);
    for (int b = 0; b < DUP_BANDS; b++) {
        uint32_t hz = (uint32_t)s->dup_offset_khz[b] * 1000u;

        offset_set[b] = offset_valid(b, hz) ? hz : 0;
    }
    if (duplex_set_channel(s->cp_ch_hz, s->cp_ch_tx_hz) < 0)
        duplex_set_channel(0, 0);       /* not a channel's: the band's */
}

void duplex_store(struct settings *s)
{
    int d = dir_set, a = auto_set;

    s->dup_dir = (uint8_t)(d == DUP_MINUS ? DUP_SAVED_MINUS : d == DUP_PLUS ? DUP_SAVED_PLUS : 0);
    s->dup_auto = (uint8_t)(a == DUP_AUTO_OFF ? DUP_AUTO_SAVED_OFF : a == DUP_AUTO_ON ? DUP_AUTO_SAVED_ON : 0);
    for (int b = 0; b < DUP_BANDS; b++)
        s->dup_offset_khz[b] = (uint16_t)(offset_set[b] / 1000u);
    s->pad886[0] = s->pad886[1] = 0;
    s->cp_ch_hz = ch_hz;
    s->cp_ch_tx_hz = ch_hz ? ch_tx : 0;
}

void duplex_init(void)
{
    dir_set = DUP_SIMPLEX;
    auto_set = DUP_AUTO_DEFAULT;
    for (int b = 0; b < DUP_BANDS; b++)
        offset_set[b] = 0;
    ch_hz = ch_tx = 0;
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
