/* ui/scope_look.c: how the band scope looks. All 0 is as it always was. */
#include "host.h"
#include "../ui/scope_look.c"

int main(void)
{
    struct scope_look l = { { 0 } };
    char t[12];
    uint16_t a = 0;

    /* the defaults: nothing changes */
    CHECK_EQ(scope_look_every(&l), 1);
    CHECK_EQ(scope_look_share(&l), 57);
    CHECK_EQ(scope_look_hold(&l), 30);
    CHECK_EQ(scope_look_palette(&l), -1);
    for (int v = 0; v < 256; v++) {
        CHECK_EQ(scope_look_level(v, 0), v);
        CHECK_EQ(scope_look_average(&l, &a, (uint8_t)v), v);
    }
    /* strength: the noise stays, signals grow, never out of 0..255, never backwards */
    for (int s = STRENGTH_MIN; s <= STRENGTH_MAX; s++)
        for (int v = 0, was = 0; v < 256; v++) {
            int o = scope_look_level(v, s);

            CHECK(o >= was && o <= 255);
            CHECK(v > SLK_FLOOR || o == v);
            CHECK(s < 0 ? o <= v : o >= v);
            was = o;
        }
    CHECK_EQ(scope_look_level(100, 5), 160);
    /* every item steps through all its values and stops at both ends */
    for (int i = 0; i < SLK_N; i++) {
        int n = 1, want = i == SLK_STRENGTH ? 13 : values[i], seen = 0;

        l = (struct scope_look){ { 0 } };
        CHECK(!scope_look_step(&l, i, -100) || 1);
        CHECK(!scope_look_step(&l, i, -1));
        do {
            struct scope_look v = l;

            scope_look_valid(&v);
            CHECK_EQ(v.v[i], l.v[i]);
            CHECK(scope_look_text(&l, i, t)[0]);
            seen += l.v[i] == 0;
        } while (scope_look_step(&l, i, 1) && n++ < 50);
        CHECK_EQ(n, want);
        CHECK_EQ(seen, 1);
        CHECK(scope_look_name(i)[0]);
        l.v[i] = 100;                   /* another program's value: the default */
        scope_look_valid(&l);
        CHECK_EQ(l.v[i], 0);
    }
    CHECK(!scope_look_step(&l, SLK_N, 1) && !scope_look_step(&l, -1, 1));
    /* the average: comes to a steady level, and a short spike is smaller */
    l = (struct scope_look){ { 0 } };
    l.v[SLK_AVERAGE] = 3;
    a = 0;
    for (int i = 0; i < 60; i++)
        scope_look_average(&l, &a, 255);
    CHECK(scope_look_average(&l, &a, 255) >= 254);
    a = 40 << 8;
    CHECK_EQ(scope_look_average(&l, &a, 200), 80);
    CHECK_EQ(scope_look_average(&l, &a, 40), 70);
    return check_done("test_scope_look");
}
