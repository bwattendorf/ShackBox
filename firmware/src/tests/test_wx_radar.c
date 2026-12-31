/* apps/weather/wx_radar.c: the radar picture's request (its view, no closer
 * than a tenth of a degree, the numbers as the server reads them) and its
 * answer: a real one and made-up ones against pixels worked out elsewhere;
 * every cut and thousands of damaged ones refused or drawn, never outside
 * the picture (guard words round it; run with SAN=1 too); the marks. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "host.h"
#include "../apps/weather/wx_radar.c"
#include "wx_radar_png.h"

#define N (WXR_W * WXR_H)
static uint16_t mem[N + 32], *fb = mem + 16;
static struct wxr_work w;

static uint32_t crc(const void *p, uint32_t n)
{
    const uint8_t *b = p;
    uint32_t c = ~0u;

    while (n--) {
        c ^= *b++;
        for (int i = 0; i < 8; i++)
            c = c >> 1 ^ (c & 1 ? 0xEDB88320u : 0);
    }
    return ~c;
}

static int guards(void)
{
    for (int i = 0; i < 16; i++)
        if (mem[i] != 0xA55A || mem[N + 16 + i] != 0xA55A)
            return 0;
    return 1;
}

static int blank(void)
{
    for (int i = 0; i < N; i++)
        if (fb[i] != WXR_BG)
            return 0;
    return 1;
}

static void test_png(void)
{
    static uint8_t bad[32768];

    for (int i = 0; i < 16; i++)
        mem[i] = mem[N + 16 + i] = 0xA55A;
    for (unsigned k = 0; k < sizeof pngs / sizeof pngs[0]; k++) {
        CHECK_EQ(wxr_decode(&w, pngs[k].png, pngs[k].n, fb), WXR_OK);
        CHECK_EQ(crc(fb, N * 2), pngs[k].crc);
    }
    /* cut short: refused, and nothing of the last picture left */
    for (unsigned n = 0; n < pngs[0].n - 20; n += 7) {
        CHECK(wxr_decode(&w, pngs[0].png, n, fb) < 0);
        CHECK(blank());
    }
    /* another size, kind or interlace */
    CHECK(pngs[1].n <= sizeof bad);
    for (int at = 16; at < 29; at++) {
        memcpy(bad, pngs[1].png, pngs[1].n);
        bad[at] ^= 1;
        CHECK_EQ(wxr_decode(&w, bad, pngs[1].n, fb), WXR_KIND);
    }
    CHECK_EQ(wxr_decode(&w, (const uint8_t *)"HTTP/1.0 200 OK, not a picture", 30, fb), WXR_NOT_PNG);
    /* damaged anywhere */
    srand(705);
    for (int t = 0; t < 1500; t++) {
        unsigned k = (unsigned)t % (sizeof pngs / sizeof pngs[0]);
        int r;

        memcpy(bad, pngs[k].png, pngs[k].n);
        for (int i = 0; i < 1 + t % 4; i++)
            bad[rand() % (int)pngs[k].n] = (uint8_t)rand();
        r = wxr_decode(&w, bad, pngs[k].n, fb);
        CHECK(r == WXR_OK || (r < 0 && blank()));
        CHECK(guards());
    }
}

static void test_colours(void)
{
    CHECK_EQ(colour(0x10, 0x14, 0x1C), WXR_BG);             /* the background stays */
    CHECK_EQ(colour(0, 0, 0), WXR_RGB(0x90, 0x98, 0xA8));   /* a border: light */
    CHECK_EQ(colour(0, 255, 0), WXR_RGB(0, 255, 0));        /* rain: as sent */
    CHECK_EQ(colour(0x30, 0x30, 0x30), WXR_RGB(0x30, 0x30, 0x30));
}

static void test_view(void)
{
    struct wxr_view v;
    char p[WXR_PATH_MAX];
    int x, y;

    wxr_view(&v, WXR_ZOOM_ALL, 0, 0);
    CHECK(wxr_path(&v, p, sizeof p) > 0);
    CHECK(strstr(p, "&bbox=-126.000,22.700,-66.000,51.300") != 0);
    CHECK(strstr(p, "width=384&height=226&") != 0 && strstr(p, "layers=regions_bref_qcd,geopolitical&") != 0);
    CHECK_EQ(wxr_path(&v, p, 40), -1);
    /* no closer than a tenth of a degree: neighbours ask for the same picture */
    for (int z = 0; z < WXR_ZOOM_ALL; z++) {
        struct wxr_view a, b;

        wxr_view(&a, z, 38012345, -97043210);
        wxr_view(&b, z, 38049999, -96950001);
        CHECK(!memcmp(&a, &b, sizeof a));
        CHECK_EQ(a.south + a.north, 2 * 38000000);
        CHECK(labs((long)a.west + a.east + 2L * 97000000) <= 2);
        /* square on the ground: wide / high = 384 / 226 / cos 38 */
        CHECK(labs((long)((int64_t)(a.east - a.west) * 78801 / 100000 * WXR_H / WXR_W - (a.north - a.south))) <
              (a.north - a.south) / 500);
        CHECK(!wxr_xy(&a, 38012345, -97043210, &x, &y) && abs(x - WXR_W / 2) < 20 && abs(y - WXR_H / 2) < 12);
    }
    /* every place there is: whole, in order, inside the world's width */
    for (int la = -90; la <= 90; la += 3)
        for (int lo = -180; lo <= 180; lo += 5)
            for (int z = 0; z < WXR_ZOOMS; z++) {
                wxr_view(&v, z, la * 1000000, lo * 1000000);
                CHECK(v.west < v.east && v.south < v.north && v.west >= -180000000 && v.east <= 180000000);
                CHECK(wxr_path(&v, p, sizeof p) > 0);
            }
    v = (struct wxr_view){ -71345678, -50000, -999, 999999 };
    wxr_path(&v, p, sizeof p);
    CHECK(strstr(p, "&bbox=-71.345,-0.050,0.000,0.999") != 0);
    CHECK(wxr_covered(39000000, -98000000) && wxr_covered(61000000, -150000000) && wxr_covered(21000000, -157000000));
    CHECK(wxr_covered(18400000, -66000000) && wxr_covered(13500000, 144800000));
    CHECK(!wxr_covered(51500000, 0) && !wxr_covered(-34000000, 151000000) && !wxr_covered(36000000, 140000000));
}

static void test_marks(void)
{
    struct wxr_view v;

    for (int i = 0; i < 16; i++)
        mem[i] = mem[N + 16 + i] = 0xA55A;
    for (int z = 0; z < WXR_ZOOMS; z++)
        for (int mi = 0; mi < 2; mi++) {
            int step, x, y;

            memset(fb, 0, N * 2);
            wxr_view(&v, z, 38000000, -97000000);
            step = wxr_marks(&v, 38000000, -97000000, mi, fb);
            CHECK(z == WXR_ZOOM_ALL || step > 0);           /* rings at every near view, in either unit */
            CHECK(!wxr_xy(&v, 38000000, -97000000, &x, &y) && fb[y * WXR_W + x] == 0xFFFF);
            CHECK(guards());
        }
    /* at the picture's very edge: cut, nothing outside */
    wxr_view(&v, 1, 38000000, -97000000);
    wxr_marks(&v, v.north, v.west, 1, fb);
    wxr_marks(&v, v.south + 1, v.east - 1, 1, fb);
    CHECK(guards());
    CHECK_EQ(wxr_marks(&v, 0, 0, 1, fb), 0);                /* not in it: none */
}

int main(void)
{
    test_png();
    test_colours();
    test_view();
    test_marks();
    return check_done("test_wx_radar");
}
