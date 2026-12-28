/* A call's country and flag (app/flags.c) and the message without the call
 * that is shown beside it (app/ft8_view.c ft8_rest) */
#include <string.h>
#include "host.h"
#include "flags.h"
#include "prefix.h"
#include "ft8_view.h"

static struct call_place at;

static const char *name(const char *call)
{
    return call_place(call, 0, &at) ? at.name : "";
}

static int flag_of(const char *call)
{
    return call_place(call, 0, &at) ? at.flag : -1;
}

static uint16_t px[FLAG_W * FLAG_H];

/* a pixel's parts, 0..255 */
#define R(p) ((p) >> 11 << 3)
#define G(p) (((p) >> 5 & 63) << 2)
#define B(p) (((p) & 31) << 3)
static uint16_t dot(const char *call, int x, int y)
{
    flag_draw(flag_of(call), px);
    return px[y * FLAG_W + x];
}

static const char *rest(const char *text, const char *call, int grid)
{
    static char t[40];

    ft8_rest(text, call, grid, t, sizeof t);
    return t;
}

int main(void)
{
    CHECK_EQ(flag_n_places, prefix_n_names);
    for (int i = 0; i < flag_n_places; i++)
        CHECK(flag_of_place[i] < flag_n);
    for (int i = 0; i < flag_n_uk; i++)
        CHECK(flag_uk[i].flag < flag_n);

    CHECK(!strcmp(name("DL1ABC"), "Germany") && at.sure);
    CHECK(!strcmp(name("G4ABC"), "England"));
    CHECK(!strcmp(name("GM4ABC"), "Scotland"));
    CHECK(!strcmp(name("MW0ABC"), "Wales"));
    CHECK(flag_of("GM4ABC") != flag_of("GW4ABC") && flag_of("GM4ABC") != flag_of("G4ABC"));
    CHECK(!strcmp(name("W1AW"), "United States") && at.sure);
    CHECK_EQ(flag_of("W1AW"), flag_us);
    CHECK_EQ(flag_of("K7XYZ"), flag_us);
    CHECK(!strcmp(name("KH6ABC"), "Hawaii") && !at.sure);
    CHECK_EQ(at.flag, flag_us);                 /* an island's call, or the mainland: right for both */
    CHECK_EQ(flag_of("EA8ABC"), flag_of("EA1ABC"));
    CHECK_EQ(flag_of("VE3ABC"), flag_of("VO1ABC"));
    CHECK(!strcmp(name("QQ0"), ""));
    CHECK(!strcmp(name(""), ""));

    /* the flags are the right ones, seen by their colours: Germany's three
     * stripes, France's, Japan's disc, Italy's and Ireland's order */
    CHECK(R(dot("DL1ABC", 8, 1)) < 60 && R(dot("DL1ABC", 8, 6)) > 180 && G(dot("DL1ABC", 8, 6)) < 60);
    CHECK(G(dot("DL1ABC", 8, 10)) > 160 && B(dot("DL1ABC", 8, 10)) < 60);
    CHECK(B(dot("F5ABC", 1, 6)) > R(dot("F5ABC", 1, 6)) && R(dot("F5ABC", 14, 6)) > B(dot("F5ABC", 14, 6)));
    CHECK(R(dot("JA1ABC", 8, 6)) > 150 && G(dot("JA1ABC", 8, 6)) < 60 && G(dot("JA1ABC", 1, 1)) > 220);
    CHECK(G(dot("I1ABC", 1, 6)) > R(dot("I1ABC", 1, 6)) && R(dot("I1ABC", 14, 6)) > G(dot("I1ABC", 14, 6)));
    flag_draw(-1, px);                          /* never past the table */
    flag_draw(9999, px);

    /* the message without its sender, and without the locator when asked */
    CHECK(!strcmp(rest("CQ DL1ABC JO62", "DL1ABC", 1), "CQ JO62"));
    CHECK(!strcmp(rest("CQ DL1ABC JO62", "DL1ABC", 0), "CQ"));
    CHECK(!strcmp(rest("CQ DX DL1ABC JO62", "DL1ABC", 0), "CQ DX"));
    CHECK(!strcmp(rest("K1ABC W9XYZ EN52", "W9XYZ", 1), "K1ABC EN52"));
    CHECK(!strcmp(rest("K1ABC W9XYZ R-09", "W9XYZ", 0), "K1ABC R-09"));     /* a report stays */
    CHECK(!strcmp(rest("K1ABC W9XYZ RR73", "W9XYZ", 0), "K1ABC RR73"));     /* not a locator */
    CHECK(!strcmp(rest("K1ABC W9XYZ R EN52", "W9XYZ", 0), "K1ABC R"));
    CHECK(!strcmp(rest("TNX BOB 73 GL", "", 0), "TNX BOB 73 GL"));
    CHECK(!strcmp(rest("K1ABC K1ABC 73", "K1ABC", 1), "K1ABC 73"));         /* one of them only */
    {
        char t[6];

        ft8_rest("K1ABC W9XYZ R-09", "W9XYZ", 1, t, sizeof t);
        CHECK(!strcmp(t, "K1ABC"));             /* no room: whole words, ended */
    }
    return check_done("test_flags");
}
