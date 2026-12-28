/* ft8_list.c: which decodes the FT8 page shows, and their order */
#include "host.h"
#include "../app/ft8_list.c"

static struct ft8_item mk(uint32_t num, const char *call, int snr, int hz, int km)
{
    struct ft8_item x;

    memset(&x, 0, sizeof x);
    x.num = num;
    x.snr = (int16_t)snr;
    x.hz = (uint16_t)hz;
    x.km = km;
    format(x.call, sizeof x.call, "%s", call);
    return x;
}

/* the numbers left, as "5 3 1" */
static int is(const struct ft8_opt *o, const struct ft8_item *in, int n, const char *want)
{
    struct ft8_item it[64];
    char t[400] = "";
    int of;

    memcpy(it, in, (unsigned)n * sizeof *it);
    n = ft8_list(o, it, n, &of);
    CHECK(of >= n);
    for (int i = 0; i < n; i++)
        format(t + strlen(t), (int)(sizeof t - strlen(t)), "%s%u", i ? " " : "", (unsigned)it[i].num);
    return !strcmp(t, want);
}

static void saved(void)
{
    struct ft8_opt o, p;
    uint8_t b[2] = { 0, 0 }, c[2];

    ft8_opt_read(b, &o);
    CHECK(!o.sort && !o.who && !o.where && !o.snr && !o.km && !o.worked && !o.needed);
    CHECK_EQ(ft8_opt_filters(&o), 0);
    for (unsigned v = 0; v < 65536; v++) {      /* any two bytes: in range, and kept as read */
        int ok;

        b[0] = (uint8_t)v;
        b[1] = (uint8_t)(v >> 8);
        ft8_opt_read(b, &o);
        ok = o.sort < FT8_SORTS && o.who < FT8_WHOS && o.where < FT8_WHERES && o.snr < FT8_SNR_STEPS &&
             o.km < FT8_KM_STEPS && o.worked < 2 && o.needed < 2;
        ft8_opt_write(&o, c);
        ft8_opt_read(c, &p);
        if (!ok || memcmp(&o, &p, sizeof o))
            CHECK_EQ((int)v, -1);
    }
    memset(&o, 0xFF, sizeof o);                 /* -1s: the defaults, the three switches on */
    ft8_opt_write(&o, c);
    CHECK_EQ(c[0], 0x60);
    CHECK_EQ(c[1], 0x80);
    memset(&o, 0, sizeof o);
    o.plain = 1;
    CHECK_EQ(ft8_opt_filters(&o), 0);           /* it hides no station */
    memset(&o, 0, sizeof o);
    o.sort = FT8_BY_CALL;
    CHECK_EQ(ft8_opt_filters(&o), 0);           /* an order hides nothing */
    for (int i = 1; i < FT8_SNR_STEPS; i++)
        CHECK(i == 1 || ft8_list_snr(i) > ft8_list_snr(i - 1));
    for (int i = 1; i < FT8_KM_STEPS; i++)
        CHECK(ft8_list_km(i) > ft8_list_km(i - 1));
    CHECK_EQ(ft8_list_snr(99), 0);
    CHECK_EQ(ft8_list_km(-1), 0);
}

static void orders(void)
{
    struct ft8_item x[6] = {
        mk(1, "K1ABC", -5, 900, 300), mk(2, "JA1XYZ", -17, 400, 10900), mk(3, "", 3, 2000, -1),
        mk(4, "DL1ABC", -8, 1500, 6000), mk(5, "K1ABC", -12, 910, 300), mk(6, "W9XYZ", -8, 700, 1200),
    };
    struct ft8_opt o;

    memset(&o, 0, sizeof o);
    CHECK(is(&o, x, 6, "6 5 4 3 2 1"));         /* every message, the newest first */
    o.sort = FT8_BY_SNR;                        /* K1ABC once, as heard last; the same dB: the newer */
    CHECK(is(&o, x, 6, "3 6 4 5 2"));
    o.sort = FT8_BY_KM;
    CHECK(is(&o, x, 6, "2 4 6 5 3"));
    o.sort = FT8_BY_HZ;
    CHECK(is(&o, x, 6, "2 6 5 4 3"));
    o.sort = FT8_BY_CALL;                       /* no call: the end */
    CHECK(is(&o, x, 6, "4 2 5 6 3"));
    x[1].me = 1;                                /* calling us: on top, but in its time by time */
    CHECK(is(&o, x, 6, "2 4 5 6 3"));
    o.sort = FT8_BY_TIME;
    CHECK(is(&o, x, 6, "6 5 4 3 2 1"));
    CHECK(is(&o, x, 0, ""));
}

static void filters(void)
{
    struct ft8_item x[5] = {
        mk(1, "K1ABC", -5, 900, 300), mk(2, "JA1XYZ", -17, 400, 10900), mk(3, "F5ABC", 3, 2000, -1),
        mk(4, "DL1ABC", -10, 1500, 6000), mk(5, "W9XYZ", -20, 700, 1000),
    };
    struct ft8_opt o;

    x[0].cq = x[1].cq = 1;
    x[3].bye = 1;
    x[1].cont = x[1].dxcc = x[3].cont = x[3].dxcc = x[2].dxcc = 1;
    x[4].worked = 1;
    x[1].needed = 1;
    memset(&o, 0, sizeof o);
    o.who = FT8_WHO_CQ;
    CHECK_EQ(ft8_opt_filters(&o), 1);
    CHECK(is(&o, x, 5, "2 1"));
    o.who = FT8_WHO_FREE;
    CHECK(is(&o, x, 5, "4 2 1"));
    o.who = 0;
    o.where = FT8_OTHER_DXCC;
    CHECK(is(&o, x, 5, "4 3 2"));
    o.where = FT8_OTHER_CONT;
    CHECK(is(&o, x, 5, "4 2"));
    o.where = 0;
    o.snr = 3;                                  /* -10 and better */
    CHECK(is(&o, x, 5, "4 3 1"));
    o.snr = 0;
    o.km = 2;                                   /* 1000 km and more; not known: hidden */
    CHECK(is(&o, x, 5, "5 4 2"));
    o.km = 0;
    o.worked = 1;
    CHECK(is(&o, x, 5, "4 3 2 1"));
    o.worked = 0;
    o.needed = 1;
    CHECK(is(&o, x, 5, "2"));
    /* together, and what is to us through all of them */
    o.worked = o.who = o.where = o.snr = 1;
    o.km = 5;
    x[4].me = 1;
    CHECK(is(&o, x, 5, "5 2"));
    /* a station whose newest message is hidden: not its older one instead */
    memset(&o, 0, sizeof o);
    o.sort = FT8_BY_SNR;
    o.who = FT8_WHO_CQ;
    x[0] = mk(1, "DL1ABC", -5, 900, 300);
    x[0].cq = 1;
    x[4].me = 0;
    CHECK(is(&o, x, 5, "2"));
}

int main(void)
{
    saved();
    orders();
    filters();
    return check_done("test_ft8_list");
}
