/* The entry card's "needed" line (qso_needed.h) from the NEEDED engine
 * (needed.h): the record about to be saved, as the engine asks it. Both
 * headers are read here, so the two can not drift apart unseen. */
#include <string.h>
#include "qso_needed.h"
#include "needed.h"
#include "lang.h"

/* crates/logbook/src/band.rs */
static const struct { const char *name; uint32_t lo, hi; } bands[] = {
    { "2190M", 135700u, 137800u },
    { "630M", 472000u, 479000u },
    { "560M", 501000u, 504000u },
    { "160M", 1800000u, 2000000u },
    { "80M", 3500000u, 4000000u },
    { "60M", 5060000u, 5450000u },
    { "40M", 7000000u, 7300000u },
    { "30M", 10100000u, 10150000u },
    { "20M", 14000000u, 14350000u },
    { "17M", 18068000u, 18168000u },
    { "15M", 21000000u, 21450000u },
    { "12M", 24890000u, 24990000u },
    { "10M", 28000000u, 29700000u },
    { "8M", 40000000u, 45000000u },
    { "6M", 50000000u, 54000000u },
    { "5M", 54000001u, 69900000u },
    { "4M", 70000000u, 71000000u },
    { "2M", 144000000u, 148000000u },
    { "1.25M", 222000000u, 225000000u },
    { "70CM", 420000000u, 450000000u },
    { "33CM", 902000000u, 928000000u },
    { "23CM", 1240000000u, 1300000000u },
    { "13CM", 2300000000u, 2450000000u },
    { "9CM", 3300000000u, 3500000000u },
};

const char *qso_needed_band(uint32_t hz)
{
    for (unsigned i = 0; i < sizeof bands / sizeof bands[0]; i++)
        if (hz >= bands[i].lo && hz <= bands[i].hi)
            return bands[i].name;
    return 0;
}

int qso_needed_path(const char *prop)
{
    if (!prop || !prop[0])
        return NEEDED_PATH_DIRECT;
    if (!strcmp(prop, "RPT"))
        return NEEDED_PATH_REPEATER;
    if (!strcmp(prop, "INTERNET") || !strcmp(prop, "ECH") || !strcmp(prop, "IRL"))
        return NEEDED_PATH_HOTSPOT;
    if (!strcmp(prop, "SAT"))
        return NEEDED_PATH_SATELLITE;
    return NEEDED_PATH_DIRECT;
}

int qso_needed_line(const struct sbx_logj_entry *e, char *out, int cap)
{
    struct needed_extra x;
    const char *band = e ? qso_needed_band(e->freq_hz) : 0;
    unsigned char c = (unsigned char)tr(STR_QSO_PATH)[0];

    if (!out || cap <= 0)
        return 0;
    out[0] = 0;
    if (!e || !e->call || !e->call[0] || !e->mode || !band)
        return 0;
    memset(&x, 0, sizeof x);
    x.grid = e->grid;
    x.state = e->state;
    x.state_sure = e->state && e->state[0];
    x.park = e->their_park;
    x.summit = e->their_sota;
    x.dxcc = (uint16_t)e->dxcc;
    return needed_line(e->call, band, e->mode, e->submode, qso_needed_path(e->prop_mode), &x,
                       c >= 0xE3 && c <= 0xE9,      /* the card in Japanese (its texts' first byte): so is this */
                       out, (uint32_t)cap);
}
