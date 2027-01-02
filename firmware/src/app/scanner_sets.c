/* The scanner's built-in receive sets: see scanner_sets.h. Receive only. */
#include "scanner_sets.h"
#include "lib.h"
#include "radio.h"

/* @n channels from @hz, @step apart: named "@name @first" and on, or with
 * @name 0 a band (named by their frequencies). In a set those with names
 * come first (scanner_ch_add). */
struct run {
    uint32_t hz, step;
    uint16_t n;
    uint8_t first;
    int8_t mode;
    const char *name, *group;
};
#define BAND(lo, step, n, group)           { lo, step, n, 0, RADIO_FM, 0, group }
#define NAMED(lo, step, n, name, first, group) { lo, step, n, first, RADIO_FM, name, group }

/* ---- 2 m: US and Canada. ARRL band plan, 2 Meters (arrl.org/band-plan,
 * read 2027-01-01): 145.20-145.50 FM repeater outputs, 146.40-146.58
 * simplex, 146.61-146.97 and 147.00-147.39 repeater outputs, 147.42-147.57
 * simplex. The plan gives no steps: these are the common ones, 20 kHz in
 * 145 (odd tens) and 15 kHz above 146; where the channels are 20 kHz apart
 * above 146, BAND with a 5 kHz step finds the others. */
static const struct run am_2m[] = {
    BAND(145210000u, 20000, 15, "145 RPT"), BAND(146610000u, 15000, 53, "146 RPT"),
    BAND(146400000u, 15000, 13, "SIMPLEX"), BAND(147420000u, 15000, 11, "SIMPLEX"), { 0 },
};
/* ---- 2 m: IARU Region 1 VHF band plan (the RSGB's page of it, rsgb.org
 * 144 MHz band, read 2027-01-01): simplex V16 145.200 to V45 145.5625,
 * repeater outputs RV46 145.575 to RV63 145.7875, 12.5 kHz apart */
static const struct run eu_2m[] = {
    BAND(145575000u, 12500, 18, "RPT"), BAND(145200000u, 12500, 30, "SIMPLEX"), { 0 },
};
/* ---- 2 m: JARL amateur band plan of 2025-07-17 (jarl.org): all modes and
 * FM 144.70-145.65, calling 145.00. The step is not in the plan: 20 kHz,
 * the usual one */
static const struct run jp_2m[] = { BAND(144700000u, 20000, 48, "2 M"), { 0 } };

/* ---- 70 cm: ARRL band plan, 70 Centimeters (as above): 442-445 and
 * 447-450 repeaters, 445-447 shared, 446.000 simplex; 25 kHz apart, the
 * common step (local plans differ) */
static const struct run am_70cm[] = {
    BAND(442000000u, 25000, 120, "442-445"), BAND(445000000u, 25000, 80, "445-447"),
    BAND(447000000u, 25000, 120, "447-450"), { 0 },
};
/* ---- 70 cm: IARU Region 1 UHF band plan (irts.ie, IARU-R1-Bandplan-VHF-UHF,
 * read 2027-01-01): channels 433.000-433.375 (repeater inputs; the UK's
 * outputs), simplex 433.400-433.575, repeater outputs 438.650-439.425 (7.6
 * MHz shift); and 434.600-434.975, the outputs 1.6 MHz above those inputs */
static const struct run eu_70cm[] = {
    BAND(433000000u, 25000, 16, "433 RPT"), BAND(434600000u, 25000, 16, "434 RPT"),
    BAND(438650000u, 12500, 63, "438 RPT"), BAND(433400000u, 25000, 8, "SIMPLEX"), { 0 },
};
/* ---- 70 cm: JARL's plan (as above): 432.10-434.00 and repeaters
 * 439-440; 20 kHz, the usual step */
static const struct run jp_70cm[] = {
    BAND(439000000u, 20000, 50, "RPT"), BAND(432100000u, 20000, 95, "SIMPLEX"), { 0 },
};

/* ---- NOAA Weather Radio, and Canada's Weatheradio: the seven channels
 * 162.400-162.550 MHz (weather.gov/nwr), 25 kHz apart */
static const struct run wx[] = { BAND(162400000u, 25000, 7, "WX"), { 0 } };

/* ---- the marine VHF band: ITU Radio Regulations Appendix 18. The ships'
 * frequencies, channels 1-28 and 60-88, where the one-frequency channels
 * (06, 09, 13, 16 ...; the US ones of 47 CFR 80.373(f) too) are heard; 70
 * (156.525) is digital selective calling, data, left out. The coast
 * stations' side of the two-frequency ones, 160.625-161.950; AIS's two
 * (161.975, 162.025) left out, and 162.000 between them. */
static const struct run marine[] = {
    NAMED(156050000u, 50000, 28, "CH", 1, "SHIP"), NAMED(156025000u, 50000, 10, "CH", 60, "SHIP"),
    NAMED(156575000u, 50000, 18, "CH", 71, "SHIP"), BAND(160625000u, 25000, 54, "COAST"), { 0 },
};

/* ---- the airband: ICAO Annex 10 Volume V, 47 CFR 87.173: voice, AM,
 * 118.000-136.975 MHz. 25 kHz apart; Europe's 8.33 kHz channels between
 * them are a BAND with an 8.33 step. */
static const struct run air[] = {
    { 118000000u, 25000, 80, 0, RADIO_AM, 0, "118-120" }, { 120000000u, 25000, 160, 0, RADIO_AM, 0, "120-124" },
    { 124000000u, 25000, 160, 0, RADIO_AM, 0, "124-128" }, { 128000000u, 25000, 160, 0, RADIO_AM, 0, "128-132" },
    { 132000000u, 25000, 200, 0, RADIO_AM, 0, "132-137" }, { 0 },
};

/* ---- the US personal radio services: FRS 47 CFR 95.563 (channels 1-22,
 * 15-22 also GMRS's repeater outputs and main channels), GMRS's 467 MHz
 * main channels 95.1763(c), MURS 95.2763 */
static const struct run frs[] = {
    NAMED(462562500u, 25000, 7, "FRS", 1, "FRS"), NAMED(467562500u, 25000, 7, "FRS", 8, "FRS"),
    NAMED(462550000u, 25000, 8, "GMRS/FRS", 15, "GMRS"), NAMED(467550000u, 25000, 8, "GMRS 467 MHz", 1, "GMRS 467"),
    NAMED(151820000u, 60000, 3, "MURS", 1, "MURS"), NAMED(154570000u, 30000, 2, "MURS", 4, "MURS"), { 0 },
};
/* ---- Europe's PMR446: ECC Decision (15)05, 446.0-446.2 MHz, 16 analogue
 * channels 12.5 kHz apart from 446.00625 */
static const struct run pmr[] = { NAMED(446006250u, 12500, 16, "PMR", 1, "PMR446"), { 0 } };

static const struct {
    const char *name;
    const struct run *plan[3];          /* SCNR_PLAN_*; 0 not there */
} sets[SCNR_SET_N] = {
    [SCNR_SET_2M] = { "2 m FM", { am_2m, eu_2m, jp_2m } },
    [SCNR_SET_70CM] = { "70 cm FM", { am_70cm, eu_70cm, jp_70cm } },
    [SCNR_SET_WX] = { "NOAA WX", { wx, 0, 0 } },
    [SCNR_SET_MARINE] = { "MARINE", { marine, marine, marine } },
    [SCNR_SET_AIR] = { "AIRBAND", { air, air, air } },
    [SCNR_SET_FRS] = { "FRS GMRS", { frs, 0, 0 } },
    [SCNR_SET_PMR] = { "PMR446", { 0, pmr, 0 } },
};

static const struct run *runs(int set, int plan)
{
    return set >= 0 && set < SCNR_SET_N && plan >= 0 && plan < 3 ? sets[set].plan[plan] : 0;
}

const char *scanner_set_name(int set, int plan)
{
    return runs(set, plan) ? sets[set].name : 0;
}

int scanner_rx_range(uint32_t hz)
{
    return ((hz >= 30000u && hz < 200000000u) || (hz >= 400000000u && hz < 470000000u)) && !scanner_hz_blocked(hz);
}

/* a set's named channels (@bands 0), or its bands, added to @l */
static void add_runs(struct scanner_list *l, const struct run *r, int bands, int (*can_tune)(uint32_t hz))
{
    char name[SCNR_NAME + 8];

    for (; r && r->n; r++) {
        uint32_t last = r->hz + r->step * (r->n - 1u);

        if (!r->name) {
            if (bands && scanner_rx_range(r->hz) && scanner_rx_range(last) && can_tune(r->hz) && can_tune(last))
                scanner_band_add(l, r->hz, r->step * 3u, r->n, r->mode, r->group);
            continue;
        }
        for (unsigned i = 0; !bands && i < r->n; i++) {
            uint32_t hz = r->hz + r->step * i;

            format(name, sizeof name, "%s %u", r->name, r->first + i);
            if (scanner_rx_range(hz) && can_tune(hz))
                scanner_ch_add(l, hz, r->mode, name, r->group);
        }
    }
}

int scanner_set_list(struct scanner_list *l, int set, int plan, int (*can_tune)(uint32_t hz))
{
    scanner_list_clear(l);
    add_runs(l, runs(set, plan), 0, can_tune);
    add_runs(l, runs(set, plan), 1, can_tune);
    return l->n;
}

_Static_assert(SCNR_LISTS + SCNR_SET_N <= SCNR_FROMS, "a part for every list and every set");

int scanner_sets_add(struct scanner_list *l, unsigned which, int plan, int (*can_tune)(uint32_t hz))
{
    int had = l->n;

    for (int set = 0; set < SCNR_SET_N; set++) {
        if (!(which >> set & 1) || !runs(set, plan) || scanner_from_begin(l, SCNR_LISTS + set, sets[set].name))
            continue;
        add_runs(l, runs(set, plan), 0, can_tune);
        for (const struct run *r = runs(set, plan); r->n; r++)
            scanner_group_add(l, r->group);     /* its bands' groups too: a part's are in one piece */
        scanner_from_end(l);
    }
    for (int k = 0; k < l->n_from; k++) {       /* the bands, after every channel written out */
        struct scanner_from *f = &l->from[k];
        int n = l->n, all = l->n_groups;

        if (f->id < SCNR_LISTS)
            continue;
        l->g0 = f->g0;
        l->n_groups = f->g0 + f->n_g;           /* its own groups alone: each is there */
        add_runs(l, runs(f->id - SCNR_LISTS, plan), 1, can_tune);
        l->n_groups = all;
        f->n = (uint16_t)(f->n + l->n - n);
    }
    return l->n - had;
}

/* ------------------------------------------------------------ BAND */

uint32_t scanner_band_step(uint32_t lo)
{
    if (lo >= 108000000u && lo < 137000000u)
        return 75000;                   /* 25 kHz: the airband */
    /* 5 kHz: short wave, and US 2 m, whose 15 and 20 kHz channels are on it */
    return lo < 30000000u || (lo >= 144000000u && lo < 148000000u) ? 15000 : 37500;
}

static const char *blanks(const char *t)
{
    while (*t == ' ')
        t++;
    return t;
}

/* a number at *@t with up to @places decimals, as a whole number of the
 * last one; *@t after it. 1, or 0: none there, or too big */
static int decimal(const char **t, int places, uint32_t *v)
{
    const char *s = blanks(*t);
    uint64_t n = 0;
    int digits = 0, dot = 0, left = places;

    for (; (*s >= '0' && *s <= '9') || (*s == '.' && !dot); s++) {
        if (*s == '.') {
            dot = 1;
            continue;
        }
        if (dot && --left < 0)
            return 0;
        n = n * 10 + (unsigned)(*s - '0');
        if (++digits > 9)
            return 0;
    }
    if (!dot)
        left = places;
    while (left-- > 0)
        n *= 10;
    if (!digits || n > 0xFFFFFFFFu)
        return 0;
    *v = (uint32_t)n;
    *t = blanks(s);
    return 1;
}

static int channels(const struct scanner_src *s)
{
    uint64_t n = s->step3 ? (uint64_t)(s->hi - s->lo) * 3u / s->step3 + 1u : 0;

    return n > SCNR_BAND_CH ? 0 : (int)n;
}

int scanner_band_parse(const char *t, struct scanner_src *s)
{
    struct scanner_src b = *s;
    uint32_t step;

    if (!decimal(&t, 6, &b.lo) || *t++ != '-' || !decimal(&t, 6, &b.hi))
        return -1;
    b.step3 = scanner_band_step(b.lo);
    if (*t == '/') {
        t++;
        if (!decimal(&t, 3, &step) || step < 100 || step > 1000000)
            return -1;
        b.step3 = step == 8330 || step == 8333 ? 25000 : step * 3;
    }
    if (*t || b.hi <= b.lo || !scanner_rx_range(b.lo) || !scanner_rx_range(b.hi) ||
        (b.lo < 200000000u) != (b.hi < 200000000u) || !channels(&b))
        return -1;
    *s = b;
    return 0;
}

static int mhz(char *t, int size, uint32_t hz)
{
    int n = format(t, size, "%u.%06u", (unsigned)(hz / 1000000u), (unsigned)(hz % 1000000u));

    for (int k = 0; k < 3 && t[n - 1] == '0'; k++)
        t[--n] = 0;                     /* to the kHz at least */
    return n;
}

void scanner_band_text(char *t, int size, const struct scanner_src *s)
{
    char lo[16], hi[16];
    unsigned step = (unsigned)(s->step3 / 3u);

    t[0] = 0;
    if (!s->lo)
        return;
    mhz(lo, sizeof lo, s->lo);
    mhz(hi, sizeof hi, s->hi);
    if (s->step3 == 25000)
        format(t, size, "%s-%s/8.33", lo, hi);
    else if (step % 1000u)
        format(t, size, step % 100u ? "%s-%s/%u.%03u" : "%s-%s/%u.%u", lo, hi, step / 1000u,
               step % 100u ? step % 1000u : step % 1000u / 100u);
    else
        format(t, size, "%s-%s/%u", lo, hi, step / 1000u);
}

int scanner_band_mode(uint32_t lo, int mode)
{
    return lo >= 108000000u && lo < 137000000u ? RADIO_AM : scanner_mode_ok(mode) ? mode : RADIO_FM;
}

int scanner_band_list(struct scanner_list *l, const struct scanner_src *s)
{
    scanner_list_clear(l);
    if (s->hi <= s->lo || !scanner_rx_range(s->lo) || !scanner_rx_range(s->hi) ||
        (s->lo < 200000000u) != (s->hi < 200000000u) || !channels(s) ||     /* a damaged file's */
        scanner_band_add(l, s->lo, s->step3, channels(s), s->mode, "BAND"))
        scanner_list_clear(l);
    return l->n;
}
