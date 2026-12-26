/* A call sign's DXCC entity, CQ zone and continent (app/dxcc.c with the
 * table tools/mkdxcc.py makes), and that what a call does not tell surely
 * says so. The calls are made up. */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../app/dxcc.h"

/* "291 sure 0 NA", "110 likely 31 OC", "none" */
static const char *say(const char *call, const char *grid)
{
    static char t[40];
    struct dxcc_info i;

    if (!dxcc_of(call, grid, &i)) {
        CHECK(!i.dxcc && !i.sure);
        return "none";
    }
    snprintf(t, sizeof t, "%d %s %d %s", i.dxcc, i.sure ? "sure" : "likely", i.cq, i.cont);
    return t;
}

int main(void)
{
    static const struct { const char *call, *grid, *want; } t[] = {
        /* home calls; how they work does not matter */
        { "DL1ABC", 0, "230 sure 14 EU" },
        { "dl1abc/p", 0, "230 sure 14 EU" },
        { "JA1ABC", 0, "339 sure 25 AS" },
        { "VK6ABC", 0, "150 sure 29 OC" },
        { "GM4ABC", 0, "279 sure 14 EU" },
        { "MM0ABC", 0, "279 sure 14 EU" },              /* Scotland, not at sea */
        { "IS0ABC", 0, "225 sure 15 EU" },
        { "SV9ABC", 0, "40 sure 20 EU" },
        { "UA9ABC", 0, "15 sure 0 AS" },
        { "VE3ABC/MOB", 0, "1 sure 4 NA" },
        /* the USA: which of its three zones is not known */
        { "W1ABC", 0, "291 sure 0 NA" },
        { "W1ABC/M", 0, "291 sure 0 NA" },
        { "W1ABC/4GA", 0, "291 sure 0 NA" },
        { "KG4ABC", 0, "291 sure 0 NA" },
        { "KG4AB", 0, "105 likely 8 NA" },
        /* its islands' prefixes are held on the mainland too: the grid says */
        { "KH6ABC", 0, "110 likely 31 OC" },
        { "KH6ABC", "BL11", "110 sure 31 OC" },
        { "KH6ABC", "EN91", "291 sure 0 NA" },
        { "W1ABC", "BP51", "6 sure 1 NA" },
        { "KP4ABC", "FK68", "202 sure 8 NA" },
        { "W1ABC", "JN18", "291 likely 0 NA" },         /* abroad, and does not say so */
        /* it says itself where it is */
        { "W1ABC/KH6", 0, "110 sure 31 OC" },
        { "KH6/W1ABC", 0, "110 sure 31 OC" },
        { "EA8/DL1ABC", 0, "29 sure 33 AF" },
        { "M/W1ABC", 0, "223 sure 14 EU" },
        { "UA9ABC/3", 0, "54 likely 16 EU" },
        { "VE3ABC/7", 0, "1 sure 3 NA" }, { "VE3ABC", 0, "1 sure 4 NA" },
        { "VE2ABC", 0, "1 sure 0 NA" }, { "VO2AB", 0, "1 sure 2 NA" },  /* Quebec is in two zones */
        { "VY0ABC", 0, "1 sure 0 NA" }, { "VE8ABC", 0, "1 sure 1 NA" }, /* Nunavut too: 1 west of 102 W, 2 east */
        { "VK2ABC", 0, "150 sure 30 OC" }, { "BY1ABC", 0, "318 sure 0 AS" },
        { "VE0ABC", 0, "1 likely 0 NA" },               /* a ship's */
        /* series divided by the call only, or with stations elsewhere */
        { "3D2AB", 0, "176 likely 32 OC" },
        { "TO5AB", 0, "227 likely 14 EU" },
        { "SV2ABC/A", 0, "236 likely 20 EU" },
        { "LU1ABC/D", 0, "100 sure 13 SA" },            /* a province, not Germany */
        /* none: at sea, in the air, two places, no call */
        { "W1ABC/MM", 0, "none" }, { "MM/W1ABC", 0, "none" }, { "W1ABC/AM", 0, "none" },
        { "KH6/W1ABC/VE3", 0, "none" }, { "4U1ABC", 0, "none" }, { "QA1ABC", 0, "none" },
        { "", 0, "none" }, { "3112345", 0, "none" }, { "<...>", 0, "none" }, { "K1", 0, "none" },
        { "HELLO", 0, "none" }, { "/", 0, "none" }, { "W1ABC/", 0, "none" }, { "A/B/C/D/E/F", 0, "none" },
        { "ABCDEFGHIJ1KLMNOPQRST", 0, "none" }, { "W1ABC 705", 0, "none" },
    };
    struct dxcc_info i;
    int many;

    for (unsigned k = 0; k < sizeof t / sizeof t[0]; k++) {
        const char *s = say(t[k].call, t[k].grid);

        if (strcmp(s, t[k].want))
            printf("%s %s: %s, not %s\n", t[k].call, t[k].grid ? t[k].grid : "", s, t[k].want);
        CHECK(!strcmp(s, t[k].want));
    }
    CHECK(!dxcc_of(0, 0, &i));
    /* a grid that is none changes nothing */
    CHECK_STR(say("KH6ABC", ""), "110 likely 31 OC");
    CHECK_STR(say("DL1ABC", "BL11"), "230 sure 14 EU");
    /* the table itself */
    CHECK(dxcc_n_keys > 1500);
    for (int k = 0; k < dxcc_n_keys; k++) {
        const struct dxcc_val *v = &dxcc_vals[dxcc_key_val[k]];

        CHECK(!k || dxcc_keys[k] > dxcc_keys[k - 1]);
        CHECK(v->dxcc > 0 && v->dxcc < 600 && v->cq <= 40 && (v->bits & DXCC_V_CONT) < 7);
        CHECK(!v->cq == !!dxcc_zones(v->dxcc, &many) || (v->cq && dxcc_zones(v->dxcc, &many) >> v->cq & 1));
    }
    for (int d = 1; d < 600; d++) {
        char cont[3];
        uint8_t cq;

        dxcc_about((uint16_t)d, cont, &cq);
        if (d == 230 || d == 291 || d == 110)
            CHECK_STR(cont, d == 230 ? "EU" : d == 291 ? "NA" : "OC");
        if (d == 110)
            CHECK_EQ(cq, 31);
        if (d == 2)                             /* (Abu Ail Island, long deleted) */
            CHECK(!cont[0] && !cq);
        CHECK(!cont[0] || cq || dxcc_zones((uint16_t)d, &many));        /* several zones: said which */
    }
    return check_done("test_dxcc");
}
