/* The IC-9700's transmit band tables: see tx_bands.h */
#ifndef SBX_PORT_IC9700
#error "the IC-9700 port is not in any build: its band tables are for its own test only"
#endif
#include "tx_bands.h"

#define N(a) ((int)(sizeof a / sizeof a[0]))

static const struct tx_guard_band us[] = {
#include "board_tx_bands_us.h"
};

static const struct tx_guard_band jp[] = {
#include "board_tx_bands_jp.h"
};

/* Ofcom OFW611 (2024-02-21), Full licence, AND the EUR version.
 * 430-432 MHz is left out: 40 W ERP there, which 75 W passes with any
 * antenna, and 431-432 not within 100 km of Charing Cross. (The IC-705's UK
 * table has 430-431: it makes 10 W.) 1240-1300 is secondary, and what the
 * UK does about ECC Decision (25)01 was not settled when this was read:
 * check again before use. */
static const struct tx_guard_band uk[] = {
    {  144000000,  146000000, "2 m" },
    {  432000000,  440000000, "70 cm" },
    { 1240000000, 1300000000, "23 cm" },
};

/* Europe's common plan: the EUR AND the Italian versions, AND ECC Decision
 * (25)01 (2025-06-27, to be in force by 2025-12-27) for 23 cm. That holds
 * narrow signals to -17 dBW EIRP (20 mW) in 1258-1296 MHz and leaves
 * 1240-1258 as it was; 1296-1298 allows 50 W, 1298-1300 more, where Italy's
 * version stops. Signals over 150 kHz wide are not allowed by this
 * table's reasoning: D-STAR DD is about that wide, so it needs its own
 * check. Countries differ (Austria: 10 W and 16 kHz). */
static const struct tx_guard_band eu[] = {
    {  144000000,  146000000, "2 m" },
    {  430000000,  434000000, "70 cm" },
    {  435000000,  438000000, "70 cm" },
    { 1240000000, 1245000000, "23 cm" },
    { 1296000000, 1298000000, "23 cm" },
};

/* A radio whose region is not known: only what every table here and every
 * version of Icom's allows. No 70 cm and no 23 cm: Taiwan's version and
 * the UK's table have no 70 cm in common. */
static const struct tx_guard_band narrow[] = {
    {  144000000,  146000000, "2 m" },
};

const struct tx_guard_band *ic9700_tx_plan(int region, int *n)
{
    switch (region) {
    case TXG_REGION_US: *n = N(us); return us;
    case TXG_REGION_JP: *n = N(jp); return jp;
    case TXG_REGION_UK: *n = N(uk); return uk;
    case TXG_REGION_EU: *n = N(eu); return eu;
    case TXG_REGION_NARROW: *n = N(narrow); return narrow;
    default: *n = 0; return 0;
    }
}

static const struct tx_guard_band usa_v[] = {
    { 144000000, 148000000, "2 m" }, { 430000000, 450000000, "70 cm" }, { 1240000000, 1300000000, "23 cm" },
};
static const struct tx_guard_band eur_v[] = {
    { 144000000, 146000000, "2 m" }, { 430000000, 440000000, "70 cm" }, { 1240000000, 1300000000, "23 cm" },
};
static const struct tx_guard_band itr_v[] = {
    { 144000000, 146000000, "2 m" }, { 430000000, 434000000, "70 cm" }, { 435000000, 438000000, "70 cm" },
    { 1240000000, 1245000000, "23 cm" }, { 1270000000, 1298000000, "23 cm" },
};
static const struct tx_guard_band tpe_v[] = {
    { 144000000, 146000000, "2 m" }, { 430000000, 432000000, "70 cm" }, { 1260000000, 1265000000, "23 cm" },
};
/* Korea's and Japan's are alike */
static const struct tx_guard_band kor_v[] = {
    { 144000000, 146000000, "2 m" }, { 430000000, 440000000, "70 cm" }, { 1260000000, 1300000000, "23 cm" },
};

const struct tx_guard_band *ic9700_stock_plan(enum ic9700_version v, int *n)
{
    switch (v) {
    case IC9700_USA: *n = N(usa_v); return usa_v;
    case IC9700_EUR: *n = N(eur_v); return eur_v;
    case IC9700_ITR: *n = N(itr_v); return itr_v;
    case IC9700_TPE: *n = N(tpe_v); return tpe_v;
    case IC9700_KOR:
    case IC9700_JPN: *n = N(kor_v); return kor_v;
    default: *n = 0; return 0;
    }
}

int ic9700_tx_inside(const struct tx_guard_band *b, int n, uint32_t lo, uint32_t hi)
{
    for (int i = 0; i < n; i++)
        if (lo <= hi && lo >= b[i].lo && hi <= b[i].hi)
            return 1;
    return 0;
}
