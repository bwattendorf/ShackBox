/* aprs_scr.c: the full-screen APRS map's view, held to the street map
 * reader's own projection (the host library's sbx_map_*); symbols and
 * labels that never cover one another or the keys; what a finger touches;
 * the list's order; the symbols. */
#include "host.h"
#include "../app/aprs_scr.c"
#include "../app/aprs_sym.c"
#include "../app/maiden.c"
#include "shackbox_map.h"
#include <stdlib.h>
#include <string.h>

static uint32_t seed = 12345;
static int rnd(int n)
{
    seed = seed * 1103515245u + 12345u;
    return (int)((seed >> 8) % (uint32_t)n);
}

static int near_by(int a, int b, int by) { return a - b <= by && b - a <= by; }

/* a place's pixel is where the street map draws it, everywhere */
static void view(void)
{
    static const int32_t at[][2] = { { 41123456, -73654321 }, { 0, 0 }, { -33870000, 151210000 }, { 64100000, -21900000 },
                                     { 51500000, 179990000 }, { 10000000, -179990000 }, { 78200000, 15600000 } };
    static const uint32_t mpp[] = { 5, 20, 100, 500, 2000 };
    struct asv v;

    CHECK_EQ(asv_set(&v, 90000001, 0, 10, 480, 272), -1);
    CHECK_EQ(asv_set(&v, 0, 180000001, 10, 480, 272), -1);
    CHECK_EQ(asv_set(&v, 0, 0, 0, 480, 272), -1);
    CHECK_EQ(asv_set(&v, 0, 0, 10, 0, 272), -1);
    for (unsigned i = 0; i < sizeof at / sizeof at[0]; i++)
        for (unsigned s = 0; s < 5; s++) {
            int bad = 0, back = 0, bar_px;
            uint32_t m;
            uint16_t px;

            CHECK_EQ(asv_set(&v, at[i][0], at[i][1], mpp[s], 480, 272), 0);
            CHECK_EQ(sbx_map_set_view(at[i][0], at[i][1], mpp[s], 480, 272), 0);
            for (int k = 0; k < 400; k++) {
                int x0 = rnd(480), y0 = rnd(272), x, y;
                int32_t lat, lon, la, lo;
                int16_t sx, sy;

                sbx_map_from_screen((int16_t)x0, (int16_t)y0, &lat, &lon);
                asv_at(&v, x0, y0, &la, &lo);
                bad += asv_xy(&v, lat, lon, &x, &y) || !near_by(x, x0, 1) || !near_by(y, y0, 1);
                if (!sbx_map_to_screen(lat, lon, &sx, &sy))
                    bad += !near_by(x, sx, 1) || !near_by(y, sy, 1);
                back += asv_xy(&v, la, lo, &x, &y) || !near_by(x, x0, 1) || !near_by(y, y0, 1);
            }
            CHECK_EQ(bad, 0);
            CHECK_EQ(back, 0);
            m = asv_bar(mpp[s], 90, &bar_px);
            CHECK(bar_px <= 90 && bar_px * mpp[s] <= m);
            {
                uint32_t rm;

                CHECK_EQ(sbx_map_scale_bar(90, &rm, &px), 0);
                CHECK_EQ(rm, m);
                CHECK_EQ(px, bar_px);
            }
        }
    /* dragged: what was under the finger still is */
    asv_set(&v, 41123456, -73654321, 100, 480, 272);
    for (int k = 0; k < 200; k++) {
        int dx = rnd(400) - 200, dy = rnd(200) - 100, x, y;
        int32_t lat, lon;

        asv_at(&v, 240, 136, &lat, &lon);
        asv_drag(&v, dx, dy);
        CHECK(!asv_xy(&v, lat, lon, &x, &y) && near_by(x, 240 + dx, 1) && near_by(y, 136 + dy, 1));
    }
    /* dragged at the largest scale for ever: still a place */
    asv_set(&v, 80000000, 170000000, 50000, 480, 272);
    for (int k = 0; k < 500; k++) {
        asv_drag(&v, k & 1 ? 470 : -470, 260);
        CHECK(v.lat <= 90000000 && v.lat >= -90000000 && v.lon <= 180000000 && v.lon >= -180000000 && v.cos);
    }
    {
        int x, y;

        asv_set(&v, 0, 0, 5, 480, 272);
        CHECK_EQ(asv_xy(&v, 0, 90000000, &x, &y), -1);      /* too far for a pixel */
    }
}

static void path(void)
{
    int d;

    CHECK_EQ(asv_path(41000000, -73000000, 41000000, -73000000, &d), 0);
    CHECK_EQ(d, 0);
    CHECK(near_by((int)asv_path(41000000, -73000000, 41100000, -73000000, &d), 11119, 3));
    CHECK_EQ(d, 0);
    asv_path(41000000, -73000000, 40900000, -73000000, &d);
    CHECK_EQ(d, 180);
    asv_path(41000000, -73000000, 41000000, -72900000, &d);
    CHECK_EQ(d, 90);
    asv_path(41000000, -73000000, 41000000, -73100000, &d);
    CHECK_EQ(d, 270);
    asv_path(0, 0, 100000, 100000, &d);
    CHECK_EQ(d, 45);
    asv_path(0, 0, -100000, -100000, &d);
    CHECK_EQ(d, 225);
    asv_path(0, 0, 100000, -100000, &d);
    CHECK_EQ(d, 315);
    asv_path(0, 179950000, 0, -179950000, &d);              /* over the date line */
    CHECK_EQ(d, 90);
    for (int k = 0; k < 500; k++) {                         /* as the library has it */
        int32_t la = rnd(120000000) - 60000000, lo = rnd(340000000) - 170000000;
        int32_t la2 = la + rnd(4000000) - 2000000, lo2 = lo + rnd(4000000) - 2000000;
        int want = sbx_map_bearing_deg(la, lo, la2, lo2);
        uint32_t m = asv_path(la, lo, la2, lo2, &d), lib = sbx_map_distance_m(la, lo, la2, lo2);

        CHECK(d >= 0 && d < 360 && (near_by(d, want, 1) || near_by(d, want, 359) != near_by(d, want, 358)));
        CHECK(m <= lib + lib / 100 + 1000 && lib <= m + m / 100 + 1000);
    }
    CHECK(near_by((int)(asv_path(40700000, -74000000, 51500000, -100000, &d) / 1000), 5570, 30));   /* New York, London */
}

static int over(struct asv_box a, struct asv_box b)
{
    return a.x < b.x + b.w && b.x < a.x + a.w && a.y < b.y + b.h && b.y < a.y + a.h;
}

/* 300 crowded screens: nothing on anything, the first one always shown whole */
static void placed(void)
{
    static struct asv_mark m[64];
    const struct asv_box keep[] = { { 424, 0, 56, 150 }, { 404, 224, 76, 48 }, { 0, 240, 250, 32 } };

    for (int t = 0; t < 300; t++) {
        int n = 1 + rnd(64), spread = t % 3 == 0 ? 60 : 480, bad = 0, labels = 0, full = 0;

        for (int i = 0; i < n; i++) {
            m[i] = (struct asv_mark){ .x = (int16_t)(rnd(spread + 40) - 20), .y = (int16_t)(rnd(312) - 20),
                                      .lw = (int16_t)(i % 7 == 6 ? 0 : 30 + rnd(50)), .town = i > n - 6 && i };
        }
        m[0].x = 200, m[0].y = 100;
        asv_place(m, n, 480, 272, keep, 3);
        CHECK_EQ(m[0].look, ASV_FULL);
        for (int i = 0; i < n; i++) {
            int in = m[i].x >= 0 && m[i].y >= 0 && m[i].x < 480 && m[i].y < 272;

            labels += m[i].label;
            full += m[i].look == ASV_FULL && !m[i].town;
            bad += !m[i].town && (m[i].look != ASV_HIDE) != in;             /* every station in the window shows */
            bad += m[i].town && m[i].look != ASV_HIDE && !m[i].label;
            if (m[i].label) {
                bad += m[i].lab.x < 0 || m[i].lab.y < 0 || m[i].lab.x + m[i].lab.w > 480 || m[i].lab.y + 16 > 272;
                for (int k = 0; k < 3; k++)
                    bad += over(m[i].lab, keep[k]);
            }
            for (int j = 0; j < n; j++) {
                if (j < i && m[i].label && m[j].label)
                    bad += over(m[i].lab, m[j].lab);
                if (j < i && m[i].look == ASV_FULL && m[j].look == ASV_FULL && !m[i].town && !m[j].town)
                    bad += over(sym_box(&m[i]), sym_box(&m[j]));
                if (m[i].label && m[j].look != ASV_HIDE && !m[j].town && (j != i))
                    bad += over(m[i].lab, sym_box(&m[j]));
            }
        }
        CHECK_EQ(bad, 0);
        CHECK(full >= 1 && (labels >= 1 || n < 3));
    }
}

static void touched(void)
{
    struct asv_mark m[4] = {
        { .x = 100, .y = 100, .lw = 60 }, { .x = 104, .y = 103, .lw = 60 }, { .x = 300, .y = 100, .lw = 60 },
        { .x = 200, .y = 200, .lw = 50, .town = 1 },
    };

    asv_place(m, 4, 480, 272, 0, 0);
    CHECK_EQ(m[0].look, ASV_FULL);
    CHECK_EQ(m[1].look, ASV_DOT);
    CHECK_EQ(asv_hit(m, 4, 99, 99), 0);
    CHECK_EQ(asv_hit(m, 4, 106, 105), 1);
    CHECK_EQ(asv_hit(m, 4, 312, 110), 2);
    CHECK_EQ(asv_hit(m, 4, m[2].lab.x + 50, m[2].lab.y + 8), 2);           /* on its call */
    CHECK_EQ(asv_hit(m, 4, m[0].lab.x + 50, m[0].lab.y + 8), 0);
    CHECK_EQ(asv_hit(m, 4, 200, 200), -1);                                  /* a town is not a station */
    CHECK_EQ(asv_hit(m, 4, 400, 250), -1);
}

static void sorted(void)
{
    const struct asv_key k[] = { { "W1AW", 5000 }, { "K1ABC-9", -1 }, { "N1XYZ", 300 }, { "K1ABC", 300 }, { "", 90000 } };
    static const uint8_t newest[] = { 0, 1, 2, 3, 4 }, call[] = { 4, 3, 1, 2, 0 }, nearest[] = { 2, 3, 0, 4, 1 };
    uint8_t o[5];

    asv_order(k, 5, ASV_NEWEST, o);
    CHECK(!memcmp(o, newest, 5));
    asv_order(k, 5, ASV_CALL, o);
    CHECK(!memcmp(o, call, 5));
    asv_order(k, 5, ASV_NEAREST, o);
    CHECK(!memcmp(o, nearest, 5));
    asv_order(k, 0, ASV_CALL, o);
}

static void icons(void)
{
    CHECK_EQ(asv_icon('/', '>'), ASI_CAR);
    CHECK_EQ(asv_icon('/', '-'), ASI_HOUSE);
    CHECK_EQ(asv_icon('/', '_'), ASI_WX);
    CHECK_EQ(asv_icon('I', '#'), ASI_TOWER);
    CHECK_EQ(asv_icon('R', '&'), ASI_GATE);
    CHECK_EQ(asv_icon('/', '['), ASI_PERSON);
    CHECK_EQ(asv_icon('\\', 'b'), ASI_DOT);
    for (int t = 0; t < 256; t++)
        for (int c = 0; c < 256; c++) {
            enum asv_icon i = asv_icon((char)t, (char)c);

            if ((unsigned)i >= ASI_N || (unsigned)asv_icon_class(i) > ASV_C_OTHER)
                CHECK(0);
        }
    for (int i = 0; i < ASI_N; i++) {
        int on = 0;

        for (int p = 0; p < ASV_SYM * ASV_SYM; p++)
            on += asv_icon_px[i][p] == 255;
        CHECK(on >= 40);                /* each has a drawing */
    }
}

int main(void)
{
    view();
    path();
    placed();
    touched();
    sorted();
    icons();
    return check_done("aprs_scr");
}
