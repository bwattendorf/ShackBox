/* app/call_alert.c: which calls are for me in each mode, one alert for one
 * call, a caller's quiet time, the limit on beeps, the missed calls' list,
 * the setting's byte. Every call and ID is made up. */
#include "host.h"
#include "lib.h"
#include "call_rx.h"
#include "../app/call_alert.c"
#include "../modes/dv_call.h"

#define DMR_ME  4201
#define P25_ME  4202
#define NXDN_ME 4203
static const struct ca_own me = { { "Q0ABC", "" }, DMR_ME, P25_ME, NXDN_ME };
static uint32_t next_id = 1;

static struct ca_call sign(int mode, const char *from, const char *to)
{
    struct ca_call c = { (uint8_t)mode, 0, 0, 0, 0, 0, from, to, next_id++ };

    return c;
}

static struct ca_call ids(int mode, uint32_t src, uint32_t dst, int flags)
{
    struct ca_call c = { (uint8_t)mode, (uint8_t)flags, 1, 0, src, dst, "", "", next_id++ };

    return c;
}

static int to(int mode, const char *dst)
{
    struct ca_call c = sign(mode, "Q0XYZ", dst);

    return ca_for_me(&c, &me);
}

static int id_to(int mode, uint32_t dst, int flags)
{
    struct ca_call c = ids(mode, 777, dst, flags);

    return ca_for_me(&c, &me);
}

static void test_signs(void)
{
    static const int modes[] = { CALL_DSTAR, CALL_YSF, CALL_M17 };

    for (int i = 0; i < 3; i++) {
        int m = modes[i];

        CHECK(to(m, "Q0ABC"));
        CHECK(to(m, "Q0ABC   "));
        CHECK(to(m, "q0abc"));
        CHECK(to(m, "Q0ABC  A"));       /* a terminal's or a module's letter */
        CHECK(to(m, "Q0ABC/P"));
        CHECK(to(m, "VE3/Q0ABC"));
        CHECK(!to(m, "Q0AB"));
        CHECK(!to(m, "Q0ABCD"));
        CHECK(!to(m, "Q0ABC AB"));
        CHECK(!to(m, "Q0ABC  1"));
        CHECK(!to(m, "CQCQCQ"));
        CHECK(!to(m, "ALL"));
        CHECK(!to(m, "@ALL"));
        CHECK(!to(m, "**********"));
        CHECK(!to(m, "/Q0ABC A"));      /* D-STAR: a repeater's area, not a station */
        CHECK(!to(m, ""));
        CHECK(!to(m, "        "));
        CHECK(!to(m, 0));
    }
    CHECK(to(CALL_YSF, "Q0ABC-BOB"));
    CHECK(!to(CALL_FDV, "Q0ABC"));      /* free text, no address */
    CHECK(!to(CALL_DMR, "Q0ABC"));      /* a talker alias is no address */
}

static void test_own_call(void)
{
    struct ca_own o = me;
    struct ca_call c = sign(CALL_DSTAR, "Q0XYZ", "Q0ABC");

    strcpy(o.call[0], "Q0ABC/P");       /* as SET > My Station may have it */
    CHECK(ca_for_me(&c, &o));
    strcpy(o.call[0], "VE3/Q0ABC");
    CHECK(ca_for_me(&c, &o));
    c.to = "VE3";                       /* a side alone is nobody's call */
    CHECK(!ca_for_me(&c, &o));
    c.to = "P";
    strcpy(o.call[0], "Q0ABC/P");
    CHECK(!ca_for_me(&c, &o));
    c.to = "Q0ABC";
    strcpy(o.call[0], "Q0OTHER");       /* the second call: the DV one beside My Station's */
    CHECK(!ca_for_me(&c, &o));
    strcpy(o.call[1], "Q0ABC");
    CHECK(ca_for_me(&c, &o));
    memset(&o, 0, sizeof o);            /* none set: never */
    CHECK(!ca_for_me(&c, &o));
    c.to = "";
    CHECK(!ca_for_me(&c, &o));
    /* my own transmission, from another radio or come back from a network */
    c.to = "Q0ABC";
    c.from = "Q0ABC  B";
    CHECK(!ca_for_me(&c, &me));
    c.from = "Q0ABC";
    CHECK(!ca_for_me(&c, &me));
    CHECK(!ca_for_me(0, &me));
    CHECK(!ca_for_me(&c, 0));
}

static void test_ids(void)
{
    static const struct { int mode; uint32_t my; } t[] = {
        { CALL_DMR, DMR_ME }, { CALL_P25, P25_ME }, { CALL_NXDN48, NXDN_ME }, { CALL_NXDN96, NXDN_ME },
    };
    struct ca_own none, all;

    memset(&none, 0, sizeof none);
    memset(&all, 0, sizeof all);
    all.dmr = all.p25 = 0xFFFFFF;
    all.nxdn = 0xFFFF;
    for (int i = 0; i < 4; i++) {
        struct ca_call c = ids(t[i].mode, 777, t[i].my, 0);

        CHECK(id_to(t[i].mode, t[i].my, 0));
        CHECK(id_to(t[i].mode, t[i].my, CALL_CRYPT));   /* encrypted: that it came, no more */
        CHECK(!id_to(t[i].mode, t[i].my, CALL_GROUP));  /* a talk group with my number */
        CHECK(!id_to(t[i].mode, t[i].my, CALL_ALL));
        CHECK(!id_to(t[i].mode, t[i].my, CALL_OTHER));
        CHECK(!id_to(t[i].mode, t[i].my + 1, 0));
        CHECK(!ca_for_me(&c, &none));
        c.dst = 0;
        CHECK(!ca_for_me(&c, &none));   /* 0 to 0 is no match */
        c = ids(t[i].mode, t[i].my, t[i].my, 0);
        CHECK(!ca_for_me(&c, &me));     /* my own */
        c = ids(t[i].mode, 777, t[i].my, 0);
        c.have_ids = 0;
        CHECK(!ca_for_me(&c, &me));
    }
    CHECK(!id_to(CALL_DMR, P25_ME, 0)); /* each mode its own ID */
    {
        struct ca_call c = ids(CALL_P25, 777, 0xFFFFFF, 0);

        CHECK(!ca_for_me(&c, &all));    /* to every unit */
        c = ids(CALL_NXDN96, 777, 0xFFFF, 0);
        CHECK(!ca_for_me(&c, &all));
    }
}

/* NXDN's eight call types: only an individual call's destination is an ID */
static void test_nxdn_types(void)
{
    CHECK_EQ(DV_F_GROUP, CALL_GROUP);
    CHECK_EQ(DV_F_CRYPT, CALL_CRYPT);
    CHECK_EQ(DV_F_ALL, CALL_ALL);
    CHECK_EQ(DV_F_OTHER, CALL_OTHER);
    for (int type = 0; type < 8; type++) {
        CHECK_EQ(id_to(CALL_NXDN48, NXDN_ME, dv_nxdn_flags(type)), type == 4);
        CHECK_EQ(id_to(CALL_NXDN96, NXDN_ME, dv_nxdn_flags(type)), type == 4);
    }
}

static void test_net(void)
{
    struct ca_call c = sign(CALL_DSTAR, "Q0XYZ", "Q0ABC");

    c.net = 1;
    CHECK(ca_for_me(&c, &me));          /* DExtra passes the header */
    c.mode = CALL_YSF;                  /* these show the room's name there, which may begin with my call */
    c.to = "Q0ABC-ROOM";
    CHECK(!ca_for_me(&c, &me));
    c.mode = CALL_M17;
    c.to = "Q0ABC";
    CHECK(!ca_for_me(&c, &me));
    c = ids(CALL_DMR, 777, DMR_ME, 0);
    c.net = 1;
    CHECK(ca_for_me(&c, &me));
}

static void test_once(void)
{
    struct ca_state s;
    struct ca_call c = sign(CALL_DSTAR, "Q0XYZ", "Q0ABC");
    uint32_t t = 5000;

    memset(&s, 0, sizeof s);
    CHECK_EQ(ca_heard(&s, &c, &me, 0, t), CA_TELL | CA_BEEP);
    CHECK_EQ(s.n, 1);
    CHECK(!strcmp(s.e[0].from, "Q0XYZ"));
    /* ten minutes of the same transmission, looked at ten times a second */
    for (int i = 0; i < 6000; i++)
        CHECK_EQ(ca_heard(&s, &c, &me, 0, t += 100), 0);
    CHECK_EQ(s.n, 1);
    CHECK_EQ(s.e[0].times, 1);
    /* again at once, the header sent again as a new call: counted, not told */
    t = 5000;
    memset(&s, 0, sizeof s);
    ca_heard(&s, &c, &me, 0, t);
    for (int i = 0; i < 17; i++) {      /* every 10 s, to 175 s */
        c.id = next_id++;
        CHECK_EQ(ca_heard(&s, &c, &me, 0, t += 10000), 0);
    }
    CHECK_EQ(s.e[0].times, 18);
    CHECK_EQ(s.n, 1);
    /* he goes on calling: told again after the quiet time, though it never was silent */
    c.id = next_id++;
    CHECK_EQ(ca_heard(&s, &c, &me, 0, t + 10000), CA_TELL | CA_BEEP);
    /* the same caller in another mode, and another caller: their own */
    c = ids(CALL_DMR, 777, DMR_ME, 0);
    CHECK(ca_heard(&s, &c, &me, 0, t + 11000) & CA_TELL);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.e[0].src, 777);
    CHECK_EQ(s.e[0].from[0], 0);
    /* no beep asked for */
    memset(&s, 0, sizeof s);
    c.id = next_id++;
    CHECK_EQ(ca_heard(&s, &c, &me, 1, t), CA_TELL);
    CHECK_EQ(s.beeps, 0);
    /* not for me: nothing changes */
    c.dst++;
    CHECK_EQ(ca_heard(&s, &c, &me, 0, t), 0);
    CHECK_EQ(s.n, 1);
}

/* a caller (or many made-up ones) can not make it beep without end */
/* a call told of before its caller was decoded: his name goes in, and it is
 * still one call and one alert */
static void test_late_caller(void)
{
    struct ca_state s;
    struct ca_call c = sign(CALL_DSTAR, "", "Q0ABC"), d = ids(CALL_DMR, 0, DMR_ME, 0);

    memset(&s, 0, sizeof s);
    CHECK_EQ(ca_heard(&s, &c, &me, 0, 1000), CA_TELL | CA_BEEP);
    c.from = "Q0XYZ";
    CHECK_EQ(ca_heard(&s, &c, &me, 0, 1500), 0);
    CHECK_EQ(ca_heard(&s, &c, &me, 0, 2000), 0);
    CHECK_EQ(s.n, 1);
    CHECK_EQ(s.e[0].times, 1);
    CHECK(!strcmp(s.e[0].from, "Q0XYZ"));
    CHECK_EQ(ca_heard(&s, &d, &me, 0, 60000), CA_TELL | CA_BEEP);
    d.src = 777;
    CHECK_EQ(ca_heard(&s, &d, &me, 0, 60500), 0);
    CHECK_EQ(s.n, 2);
    CHECK_EQ(s.e[0].src, 777);
}

static void test_beeps(void)
{
    struct ca_state s;
    int beeps = 0, in[3600 / 600] = { 0 };
    uint32_t last = 0;

    memset(&s, 0, sizeof s);
    for (uint32_t t = 1000; t < 3600000; t += 500) {    /* an hour, another ID twice a second */
        struct ca_call c = ids(CALL_DMR, 1000 + t / 500, DMR_ME, 0);

        if (ca_heard(&s, &c, &me, 0, t) & CA_BEEP) {
            CHECK(!beeps || t - last >= CA_BEEP_GAP_MS);
            last = t;
            beeps++;
            in[t / 600000]++;
        }
        CHECK(s.n <= CA_N);
    }
    CHECK(beeps >= CA_BEEPS);
    for (int i = 0; i < 6; i++)
        CHECK(in[i] <= CA_BEEPS);
    CHECK(beeps <= 6 * CA_BEEPS);
    /* the list cleared does not start the count again */
    ca_clear(&s);
    CHECK_EQ(s.n, 0);
    {
        struct ca_call c = ids(CALL_DMR, 5, DMR_ME, 0);

        CHECK_EQ(ca_heard(&s, &c, &me, 0, last + 1000), CA_TELL);
    }
}

static void test_list(void)
{
    struct ca_state s;
    struct ca_call c;
    char from[8] = "Q0AAA";
    uint32_t t = 1000;

    memset(&s, 0, sizeof s);
    for (int i = 0; i < CA_N + 2; i++) {
        from[4] = (char)('A' + i);
        c = sign(CALL_M17, from, "Q0ABC");
        CHECK(ca_heard(&s, &c, &me, 0, t += 1000));
    }
    CHECK_EQ(s.n, CA_N);
    CHECK_EQ(s.e[0].from[4], 'A' + CA_N + 1);           /* the newest first */
    CHECK_EQ(s.e[CA_N - 1].from[4], 'C');               /* the two oldest gone */
    CHECK_EQ(ca_unseen(&s), CA_N);
    ca_seen(&s, 0);
    CHECK_EQ(ca_unseen(&s), CA_N - 1);
    c = sign(CALL_M17, "Q0AAC", "Q0ABC");               /* one of them again: to the top, still one entry */
    CHECK_EQ(ca_heard(&s, &c, &me, 0, t += 1000), 0);
    CHECK_EQ(s.n, CA_N);
    CHECK_EQ(s.e[0].from[4], 'C');
    CHECK_EQ(s.e[0].times, 2);
    ca_seen(&s, -1);
    CHECK_EQ(ca_unseen(&s), 0);
    c = sign(CALL_M17, "Q0AAC", "Q0ABC");               /* seen, then he calls again: a mark, no beep yet */
    CHECK_EQ(ca_heard(&s, &c, &me, 0, t += 1000), 0);
    CHECK_EQ(ca_unseen(&s), 1);
    /* a caller's sign too long, and none at all */
    c = sign(CALL_DSTAR, "Q0ABCDEFGHIJKLMN", "Q0ABC");
    ca_heard(&s, &c, &me, 0, t);
    CHECK_EQ(strlen(s.e[0].from), CA_CALL_MAX);
    c = sign(CALL_DSTAR, 0, "Q0ABC");
    CHECK(ca_heard(&s, &c, &me, 0, t) & CA_TELL);
    CHECK_EQ(s.e[0].from[0], 0);
}

/* a contact: he called, I answered: his next overs are no news */
static void test_talk(void)
{
    struct ca_state s;
    struct ca_call c = sign(CALL_DSTAR, "Q0XYZ", "Q0ABC"), o = sign(CALL_DSTAR, "Q0NEW", "Q0ABC");
    uint32_t t = 1000;

    memset(&s, 0, sizeof s);
    CHECK(ca_heard(&s, &c, &me, 0, t));
    for (int i = 0; i < 30; i++) {      /* half an hour of overs */
        ca_i_sent(&s, t += 20000);
        CHECK_EQ(ca_unseen(&s), 0);
        c.id = next_id++;
        CHECK_EQ(ca_heard(&s, &c, &me, 0, t += 40000), 0);
        CHECK_EQ(ca_unseen(&s), 0);
    }
    CHECK(ca_heard(&s, &o, &me, 0, t += 1000) & CA_TELL);       /* another one is */
    /* over; he calls again later: news */
    c.id = next_id++;
    CHECK(ca_heard(&s, &c, &me, 0, t + CA_QUIET_MS + 1000) & CA_TELL);
    /* a transmission long after a call answers nobody */
    memset(&s, 0, sizeof s);
    c.id = next_id++;
    ca_heard(&s, &c, &me, 0, t);
    ca_i_sent(&s, t + 61000);
    CHECK_EQ(ca_unseen(&s), 1);
}

static void test_setting(void)
{
    int offs = 0, quiets = 0;

    for (int v = 0; v < 256; v++) {
        offs += ca_set_of(v) == CA_SET_OFF;
        quiets += ca_set_of(v) == CA_SET_QUIET;
    }
    CHECK_EQ(ca_set_of(0), CA_SET_ON);                  /* every older file, a reset */
    CHECK_EQ(offs, 1);                                  /* a damaged byte: as ON */
    CHECK_EQ(quiets, 1);
    CHECK_EQ(ca_set_of(ca_set_next(0)), CA_SET_QUIET);
    CHECK_EQ(ca_set_of(ca_set_next(CA_SAVED_QUIET)), CA_SET_OFF);
    CHECK_EQ(ca_set_of(ca_set_next(CA_SAVED_OFF)), CA_SET_ON);
}

int main(void)
{
    test_signs();
    test_own_call();
    test_ids();
    test_nxdn_types();
    test_net();
    test_once();
    test_late_caller();
    test_beeps();
    test_list();
    test_talk();
    test_setting();
    return check_done("test_call_alert");
}
