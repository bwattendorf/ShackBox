/* PSKReporter spots (app/pskrep.c, app/pskrep.h): the glue between the
 * radio's decodes and shackbox-modes' library (crates/pskreport through
 * shackbox_pskreport.h, its PC build linked: src/Makefile
 * TEST_SRC_pskrep). Checked here, through the firmware's own path:
 *   - nothing queued or sent without SET > Function > PSKReporter ON, our
 *     call and a locator; nothing sent without the Wi-Fi;
 *   - our locator is sent with 4 characters only, whatever we were given
 *     (Bruce's 6-character grid is private): the receiver record's bytes;
 *   - the record formats against the library's own known answer
 *     (crates/pskreport/tests/encode.rs, from PSKReporter's page);
 *   - one datagram every five minutes at most (PSKReporter's rule);
 *   - a station heard twice reported once (the library's duplicates);
 *   - never our own call, a hashed call, a dial that moved, unknown time.
 * Made-up call signs only. Without the library's PC build only the parts
 * without it are checked (it says so). */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../app/ft8_slot.c"
#include "../app/ft8_view.c"
#include "../ui/lanes.c"
#include "../app/pskrep.c"                /* wspr_slot.c: TEST_SRC_pskrep (src/Makefile) */

#define T0 1766000000u                  /* 2025-12-17 19:33:20 UTC */
#define DAY(t) ((t) - (t) % 86400u)

#ifdef PSKREP_NO_LIB
/* no library: every call refused, so nothing is ever active */
uint32_t sbx_psk_rep_work_size(int q, int s) { return 0; }
int sbx_psk_rep_work_init(void *m, uint32_t l, int q, int s, uint32_t seed) { return -1; }
void sbx_psk_rep_work_done(void *w) {}
int sbx_psk_rep_set_station_in(void *w, const char *c, const char *g, const char *a, const char *s) { return -12; }
void sbx_psk_rep_enable_in(void *w, int on, uint32_t m) {}
void sbx_psk_rep_force_templates_in(void *w) {}
int sbx_psk_rep_add_in(void *w, uint32_t m, const char *c, const char *g, uint32_t f, int mo, int snr, uint32_t s)
{ return -12; }
int sbx_psk_rep_poll_in(void *w, uint32_t m, uint32_t u, uint8_t *o, uint32_t cap) { return 0; }
#endif

static int contains(const uint8_t *b, int n, const void *s, int k)
{
    for (int i = 0; i + k <= n; i++)
        if (!memcmp(b + i, s, (unsigned)k))
            return 1;
    return 0;
}

static int has_text(const uint8_t *b, int n, const char *s)
{
    return contains(b, n, s, (int)strlen(s));
}

static unsigned be16(const uint8_t *p)
{
    return (unsigned)p[0] << 8 | p[1];
}

/* the data set with template id @id in datagram @b: its offset, -1 none */
static int set_at(const uint8_t *b, int n, unsigned id)
{
    for (int i = 16; i + 4 <= n;) {
        unsigned len = be16(b + i + 2);

        if (be16(b + i) == id)
            return i;
        if (len < 4)
            return -1;
        i += (int)len;
    }
    return -1;
}

static void text_extract(void);

static void pure_parts(void)
{
    char g[5];

    /* the setting: OFF by default (0, a reset, every older file, the old
     * OFF 1, a damaged byte); ON only for PSKREP_SAVED_ON */
    CHECK_EQ(pskrep_on_of(0), 0);
    CHECK_EQ(pskrep_on_of(1), 0);
    CHECK_EQ(pskrep_on_of(PSKREP_SAVED_ON), 1);
    for (int v = 0; v < 256; v++)
        CHECK_EQ(pskrep_on_of(v), v == PSKREP_SAVED_ON);
    CHECK(PSKREP_SAVED_ON != 0);
    /* our locator: 4 characters, upper case, never more */
    CHECK_EQ(pskrep_grid4("FN42hn", g), 0);
    CHECK_STR(g, "FN42");
    CHECK_EQ(pskrep_grid4("fn42", g), 0);
    CHECK_STR(g, "FN42");
    CHECK_EQ(pskrep_grid4("FN42HN35", g), 0);
    CHECK_STR(g, "FN42");
    CHECK_EQ(pskrep_grid4("JJ00aa", g), 0);
    CHECK_STR(g, "JJ00");
    {
        static const char *const bad[] = { "", "FN4", "FN42h", "FN42hn1", "SN42", "F142", "FNA2", "FN4X",
                                           "FN42hn351", "  42" };

        for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
            CHECK_EQ(pskrep_grid4(bad[i], g), -1);
            CHECK_STR(g, "");
        }
        CHECK_EQ(pskrep_grid4(0, g), -1);
    }
    /* a slot's time: today's; yesterday's for a slot after now */
    CHECK_EQ(pskrep_slot_unix(T0, 70380), DAY(T0) + 70380);
    CHECK_EQ(pskrep_slot_unix(T0, (T0 % 86400u) + 50), DAY(T0) + T0 % 86400u + 50);  /* a clock a little slow */
    CHECK_EQ(pskrep_slot_unix(DAY(T0) + 5, 86385), DAY(T0) - 15);      /* decoded just after midnight */
    CHECK_EQ(pskrep_slot_unix(0, 100), 0);
    CHECK_EQ(pskrep_slot_unix(T0, 86400), 0);
    CHECK_STR(PSKREP_SOFTWARE, "ShackBox " SHACKBOX_VERSION);
    text_extract();
}

/* the certain sender call from a free-text line (pskrep_text_call): a
 * "DE <call>" or a "CQ <call>" opening and nothing else. Made-up calls. */
static void text_extract(void)
{
    char c[16];
    struct { const char *text, *want; } ok[] = {
        { "CQ CQ CQ DE Q1ABC Q1ABC K", "Q1ABC" },   /* the call after DE */
        { "cq cq de q2abc q2abc k", "Q2ABC" },       /* lower case upper-cased */
        { "Q3XYZ DE Q4ABC", "Q4ABC" },               /* the sender, not the called */
        { "QRZ? DE Q5ABC/P UP 5", "Q5ABC/P" },       /* a /P call */
        { "CQ DX DE Q6ABC PSE K", "Q6ABC" },         /* CQ with a DE later */
        { "CQ Q7ABC EM12", "Q7ABC" },                /* a CQ opening, no DE */
        { "CQ DX Q8ABC", "Q8ABC" },                  /* CQ, a qualifier, the call */
        { "CQ POTA Q9ABC/P", "Q9ABC/P" },
        { "de Q0ABC de Q1BCD", "Q1BCD" },            /* the LAST DE wins */
    };
    const char *no[] = {
        "TNX FER QSO 73 GL",            /* a ragchew: no anchor */
        "RST 599 599 IN BOSTON MA",
        "DE",                           /* DE with nothing after */
        "DE K",                         /* not a call */
        "CQ CQ CQ",                     /* no call after CQ */
        "CQ DX",                        /* a qualifier, no call */
        "DE <...>",                     /* a hashed/bracket word */
        "DE ABCDE",                     /* a word with no digit: not a call */
        "DE 12345",                     /* no letter */
        "DE QQ",                        /* too short */
        "DE Q1ABCDEFGHIJK",             /* 13 chars: too long */
        "",
    };
    unsigned i;

    for (i = 0; i < sizeof ok / sizeof ok[0]; i++) {
        CHECK_EQ(pskrep_text_call(ok[i].text, c, sizeof c), 0);
        CHECK_STR(c, ok[i].want);
    }
    for (i = 0; i < sizeof no / sizeof no[0]; i++) {
        CHECK_EQ(pskrep_text_call(no[i], c, sizeof c), -1);
        CHECK_STR(c, "");
    }
    CHECK_EQ(pskrep_text_call(0, c, sizeof c), -1);
    /* a call that would not fit the caller's buffer: refused, not truncated */
    CHECK_EQ(pskrep_text_call("DE Q1ABC", c, 5), -1);
}

#ifndef PSKREP_NO_LIB

static struct pskrep p;
static uint8_t out[SBX_PSK_REP_MAX_DATAGRAM];

/* the memory lent to the library: counted, and refused while @refuse */
static int lent, refuse;
static uint32_t lent_bytes;

static void *take(uint32_t n)
{
    void *m;

    if (refuse || !(m = malloc(n + 1)))
        return 0;
    lent++;
    lent_bytes = n;
    return (char *)m + 1;               /* an odd address: the library takes any alignment */
}

static void give(void *m)
{
    lent--;
    free((char *)m - 1);
}

static void start(uint32_t seed)
{
    if (p.work)                         /* what an earlier test left lent */
        give(p.work);
    pskrep_init(&p, seed, take, give);
}

static struct ft8_line ft8(const char *text, uint32_t slot_s, uint32_t dial, int mode)
{
    struct ft8_line l;

    memset(&l, 0, sizeof l);
    snprintf(l.text, sizeof l.text, "%s", text);
    l.snr_db = -12;
    l.hz = 1200;
    l.mode = (uint8_t)mode;
    l.slot_s = slot_s;
    l.dial_hz = dial;
    return l;
}

/* @hours of a station a slot (a new call each), the settings @in, from
 * T0; each datagram's second into @at[] (@max at most): how many */
static int run(struct pskrep_in *in, int hours, uint32_t *at, int max)
{
    int got = 0;

    start(12345);
    for (uint32_t t = 0; t < (uint32_t)hours * 3600u; t++) {
        in->mono_s = 1000 + t;
        in->unix_s = T0 + t;
        if (t % 15 == 14) {
            char text[32];
            struct ft8_line l;

            unsigned k = t / 15;        /* a new call every slot */

            snprintf(text, sizeof text, "CQ K%uA%c%c FN31", k % 10, 'A' + (int)(k / 10 % 26), 'A' + (int)(k / 260 % 26));
            l = ft8(text, (T0 + t - 14) % 86400u, 14074000, FT8_M_FT8);
            (void)pskrep_ft8(&p, &l, in->mono_s, in->unix_s);
        }
        if (pskrep_step(&p, in, out, sizeof out) > 0) {
            if (got < max)
                at[got] = t;
            got++;
        }
    }
    return got;
}

/* nothing without the setting, the call, the locator; nothing sent
 * without the Wi-Fi (and nothing queued while inactive) */
static void nothing_without(void)
{
    static const struct { int on; const char *call, *grid; int wifi; } t[] = {
        { 0, "N0CALL", "FN42hn", 1 },   /* the setting OFF */
        { 1, "", "FN42hn", 1 },         /* no call */
        { 1, 0, "FN42", 1 },
        { 1, "N0CALL", "", 1 },         /* no locator */
        { 1, "N0CALL", "FN4", 1 },      /* not a locator */
        { 1, "N0CALL", "FN42hn", 0 },   /* no Wi-Fi */
    };
    uint32_t at[4];

    for (int i = 0; i < (int)(sizeof t / sizeof t[0]); i++) {
        struct pskrep_in in = { t[i].on, t[i].call, t[i].grid, t[i].wifi, 0, 0 };

        CHECK_EQ(run(&in, 2, at, 4), 0);
        CHECK_EQ(p.datagrams, 0);
        if (!t[i].wifi) {
            sbx_psk_rep_stats_t st;

            CHECK_EQ(p.active, 1);      /* the spots wait for the network */
            CHECK(!sbx_psk_rep_stats_in(p.work, &st) && st.queued > 0 && st.datagrams == 0);
            CHECK(p.work != 0 && lent == 1);
        } else {
            CHECK_EQ(p.active, 0);
            CHECK(p.work == 0 && lent == 0);    /* inactive: nothing borrowed */
        }
    }
}

/* PSKReporter's pacing through our path: the first after 1..5 minutes
 * (60 s + random 0..239 s), then at least five minutes apart, every one
 * of them; never on the slot's edge pattern */
static void five_minutes(void)
{
    struct pskrep_in in = { 1, "N0CALL", "FN42hn", 1, 0, 0 };
    uint32_t at[100];
    int n = run(&in, 6, at, 100);

    CHECK(n >= 50 && n <= 72);          /* six hours: at most one in 300 s */
    CHECK(at[0] >= 60 && at[0] <= 300);
    for (int i = 1; i < n && i < 100; i++)
        CHECK(at[i] - at[i - 1] >= 300);
}

/* the datagram: our locator 4 characters, the receiver record's bytes
 * built by the page's rules; the receiver's record format the library's
 * own known answer; the spots' calls in it, each once */
static void the_bytes(void)
{
    /* crates/pskreport/tests/encode.rs complete_datagram_with_descriptors:
     * the receiver's options template (receiverCallsign,
     * receiverLocator, decoderSoftware; enterprise 30351), id 0x9992 */
    static const uint8_t rx_template[] = {
        0x00, 0x03, 0x00, 0x24, 0x99, 0x92, 0x00, 0x03, 0x00, 0x01, 0x80, 0x02, 0xFF, 0xFF, 0x00, 0x00,
        0x76, 0x8F, 0x80, 0x04, 0xFF, 0xFF, 0x00, 0x00, 0x76, 0x8F, 0x80, 0x08, 0xFF, 0xFF, 0x00, 0x00,
        0x76, 0x8F, 0x00, 0x00,
    };
    uint8_t rx_record[64];
    int k = 4, sw = (int)strlen(PSKREP_SOFTWARE), n = 0, at;
    struct pskrep_in in = { 1, "N0CALL", "FN42hn", 1, 1000, T0 };
    struct ft8_line l1 = ft8("CQ K1ABC FN31", (T0 - 15) % 86400u, 14074000, FT8_M_FT8);
    struct ft8_line l2 = ft8("N0XYZ K2ABC -10", (T0 - 15) % 86400u, 14074000, FT8_M_FT8);
    struct ft8_line l3 = ft8("CQ K3ABC EM12", (T0 - 15) % 86400u, 7047500, FT8_M_FT4);

    /* the receiver record: set 0x9992, its length, call, locator,
     * software, zeros to a multiple of 4 */
    rx_record[k++] = 6;
    memcpy(rx_record + k, "N0CALL", 6), k += 6;
    rx_record[k++] = 4;
    memcpy(rx_record + k, "FN42", 4), k += 4;
    rx_record[k++] = (uint8_t)sw;
    memcpy(rx_record + k, PSKREP_SOFTWARE, (unsigned)sw), k += sw;
    while (k % 4)
        rx_record[k++] = 0;
    rx_record[0] = 0x99, rx_record[1] = 0x92, rx_record[2] = 0, rx_record[3] = (uint8_t)k;

    start(777);
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);     /* turned on: not due yet */
    CHECK_EQ(pskrep_ft8(&p, &l1, in.mono_s, in.unix_s), 0);
    CHECK_EQ(pskrep_ft8(&p, &l2, in.mono_s, in.unix_s), 0);
    CHECK_EQ(pskrep_ft8(&p, &l3, in.mono_s, in.unix_s), 0);
    CHECK_EQ(pskrep_ft8(&p, &l1, in.mono_s + 5, in.unix_s + 5), -7);   /* heard again: once */
    for (int t = 1; t <= 400 && n <= 0; t++) {
        in.mono_s = 1000 + (uint32_t)t;
        in.unix_s = T0 + (uint32_t)t;
        n = pskrep_step(&p, &in, out, sizeof out);
    }
    CHECK(n > 16);
    if (n <= 16)
        return;
    CHECK_EQ(be16(out), 10);            /* IPFIX */
    CHECK_EQ((int)be16(out + 2), n);
    CHECK(contains(out, n, rx_template, (int)sizeof rx_template));
    at = set_at(out, n, 0x9992);
    CHECK(at > 0 && at + k <= n && !memcmp(out + at, rx_record, (unsigned)k));
    /* never more of our locator than 4 characters, either case */
    CHECK(!has_text(out, n, "FN42hn") && !has_text(out, n, "FN42HN"));
    CHECK(!has_text(out, n, "FN42h"));
    CHECK(has_text(out, n, "K1ABC") && has_text(out, n, "K2ABC") && has_text(out, n, "K3ABC"));
    CHECK(has_text(out, n, "FN31") && has_text(out, n, "EM12"));
    CHECK(has_text(out, n, "FT8") && has_text(out, n, "FT4"));
    CHECK(!has_text(out, n, "N0XYZ"));  /* the one called, not heard */
    {   /* K1ABC once */
        int c = 0;

        for (int i = 0; i + 5 <= n; i++)
            c += !memcmp(out + i, "K1ABC", 5);
        CHECK_EQ(c, 1);
    }
    {   /* the frequency: dial + the audio of the lowest tone, 14 075 200 Hz */
        static const uint8_t f[] = { 0x00, 0xD6, 0xC5, 0x40 };

        CHECK(contains(out, n, f, 4));
    }
    {   /* the slot's start, not the decode's end */
        uint32_t s = T0 - 15;
        uint8_t b[4] = { (uint8_t)(s >> 24), (uint8_t)(s >> 16), (uint8_t)(s >> 8), (uint8_t)s };

        CHECK(contains(out, n, b, 4));
    }
    /* a 6-character grid given later: still 4 sent; another call: anew */
    CHECK_STR(p.grid, "FN42");
}

/* never reported: our own call (either case), a hashed call, free text,
 * a dial that moved in the slot, the time not known; WSPR's spots as WSPR */
static void what_is_not_reported(void)
{
    struct pskrep_in in = { 1, "N0CALL", "FN42", 1, 1000, T0 };
    struct ft8_line l;
    struct wspr_spot w;
    sbx_psk_rep_stats_t st;

    start(99);
    pskrep_step(&p, &in, out, sizeof out);
    l = ft8("CQ N0CALL FN42", 100, 14074000, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, T0), 1);
    l = ft8("K1ABC n0call -05", 100, 14074000, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, T0), 1);
    l = ft8("K1ABC <...> RR73", 100, 14074000, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, T0), 1);
    l = ft8("TNX FER QSO 73", 100, 14074000, FT8_M_FT8);
    CHECK(pskrep_ft8(&p, &l, 1000, T0) != 0);   /* no call in it: refused here or by the library */
    l = ft8("CQ K4ABC FN20", 100, 0, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, T0), 1);
    l = ft8("CQ K4ABC FN20", 100, 14074000, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, 0), 1);
    CHECK(!sbx_psk_rep_stats_in(p.work, &st) && st.queued == 0);
    memset(&w, 0, sizeof w);
    memcpy(w.call, "K5ABC", 6);
    memcpy(w.grid, "EM10", 5);
    w.freq_dhz = 15000;
    w.dial_hz = 14095600;
    w.slot_s = (T0 - 120) % 86400u;
    CHECK_EQ(pskrep_wspr(&p, &w, 1000, T0), 0);
    CHECK(!sbx_psk_rep_stats_in(p.work, &st) && st.queued == 1);
    /* inactive: nothing taken */
    in.on = 0;
    pskrep_step(&p, &in, out, sizeof out);
    CHECK(p.work == 0);                 /* turned off: dropped, the memory with it */
    CHECK_EQ(sbx_psk_rep_stats_in(p.work, &st), SBX_PSK_REP_BAD_WORK);
    l = ft8("CQ K6ABC FN20", 100, 14074000, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1001, T0 + 1), 1);
    CHECK_EQ(pskrep_wspr(&p, &w, 1001, T0 + 1), 1);
    CHECK(p.work == 0 && lent == 0);    /* turned off: the memory given back */
}

/* the station changed (another call, another square): the library starts
 * again with it; what waited for the old one is not sent under the new */
static void station_change(void)
{
    struct pskrep_in in = { 1, "N0CALL", "FN42", 1, 1000, T0 };
    struct ft8_line l = ft8("CQ K7ABC FN20", (T0 - 15) % 86400u, 14074000, FT8_M_FT8);
    int n = 0;

    start(5);
    pskrep_step(&p, &in, out, sizeof out);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, T0), 0);
    in.grid = "FN43ab";
    pskrep_step(&p, &in, out, sizeof out);
    CHECK_STR(p.grid, "FN43");
    l = ft8("CQ K8ABC FN20", (T0 - 15) % 86400u, 14074000, FT8_M_FT8);
    CHECK_EQ(pskrep_ft8(&p, &l, 1001, T0 + 1), 0);
    for (int t = 2; t <= 400 && n <= 0; t++) {
        in.mono_s = 1000 + (uint32_t)t;
        in.unix_s = T0 + (uint32_t)t;
        n = pskrep_step(&p, &in, out, sizeof out);
    }
    CHECK(n > 16);
    CHECK(n > 16 && has_text(out, n, "K8ABC") && !has_text(out, n, "K7ABC"));
    CHECK(n > 16 && has_text(out, n, "FN43") && !has_text(out, n, "FN42"));
}

/* the library's state is borrowed only while reporting is active: taken
 * when it starts, given back when it stops; no memory, nothing active and
 * nothing queued (asked again the next second), never a crash */
static void lent_only_while_active(void)
{
    struct pskrep_in in = { 1, "N0CALL", "FN42", 1, 1000, T0 };
    struct ft8_line l = ft8("CQ K1ABC FN31", (T0 - 15) % 86400u, 14074000, FT8_M_FT8);

    start(42);
    CHECK(pskrep_work_bytes() > 0 && pskrep_work_bytes() < 16 * 1024);
    CHECK(p.work == 0 && lent == 0);    /* nothing before the first step */
    refuse = 1;
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);
    CHECK(p.active == 0 && p.work == 0 && lent == 0 && p.no_room == 1);
    CHECK_EQ(pskrep_ft8(&p, &l, 1000, T0), 1);              /* not active: not taken */
    pskrep_new_socket(&p);              /* nothing lent: nothing done */
    in.mono_s++;
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);
    CHECK_EQ(p.no_room, 2);             /* asked again */
    refuse = 0;
    in.mono_s++;
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);
    CHECK(p.active == 1 && p.work != 0 && lent == 1 && lent_bytes == pskrep_work_bytes());
    CHECK_EQ(pskrep_ft8(&p, &l, in.mono_s, T0), 0);
    in.grid = "FN43";                   /* another station: the old memory back, a new one */
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);
    CHECK(p.active == 1 && lent == 1);
    {
        sbx_psk_rep_stats_t st;

        CHECK(!sbx_psk_rep_stats_in(p.work, &st) && st.queued == 0);  /* the old spot not kept */
    }
    in.on = 0;
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);
    CHECK(p.active == 0 && p.work == 0 && lent == 0);
    in.on = 1, in.call = "";            /* no call: still nothing borrowed */
    CHECK_EQ(pskrep_step(&p, &in, out, sizeof out), 0);
    CHECK(p.work == 0 && lent == 0);
}

/* the modes added in RC1: JT9 (a structured message, a grid when it has
 * one) and the free-text modes through pskrep_text (a certain call only,
 * no grid). Their spots reach a datagram with the right mode name. */
static void other_modes(void)
{
    struct pskrep_in in = { 1, "N0CALL", "FN42", 1, 1000, T0 };
    uint32_t slot = (T0 - 60) % 86400u;
    int n = 0;

    start(31);
    pskrep_step(&p, &in, out, sizeof out);
    /* JT9: the sender and its grid, reported as JT9 */
    CHECK_EQ(pskrep_jt9(&p, "CQ Q1ABC FN31", 14078700, 1000, T0, slot), 0);
    /* JT9 with no call: refused here */
    CHECK_EQ(pskrep_jt9(&p, "TNX 73", 14078700, 1000, T0, slot), 1);
    /* JT9 with no frequency or no time: refused */
    CHECK_EQ(pskrep_jt9(&p, "CQ Q2ABC FN31", 0, 1000, T0, slot), 1);
    CHECK_EQ(pskrep_jt9(&p, "CQ Q2ABC FN31", 14078700, 1000, 0, slot), 1);
    /* a free-text line with a certain call: reported as PSK31 */
    CHECK_EQ(pskrep_text(&p, "CQ CQ DE Q3ABC Q3ABC K", 14070150, SBX_PSK_REP_PSK31, 1000, T0), 0);
    /* RTTY, a DE-anchored call */
    CHECK_EQ(pskrep_text(&p, "Q9XYZ DE Q4ABC", 14083000, SBX_PSK_REP_RTTY, 1000, T0), 0);
    /* a ragchew with no certain call: nothing */
    CHECK_EQ(pskrep_text(&p, "TNX FER QSO 73 GL", 14070150, SBX_PSK_REP_PSK31, 1000, T0), 1);
    /* our own call heard back: never reported */
    CHECK_EQ(pskrep_text(&p, "CQ DE N0CALL", 14070150, SBX_PSK_REP_PSK31, 1000, T0), 1);
    /* a free-text decode with no time (clock unknown): refused */
    CHECK_EQ(pskrep_text(&p, "CQ DE Q5ABC", 14070150, SBX_PSK_REP_PSK31, 1000, 0), 1);
    {
        sbx_psk_rep_stats_t st;

        CHECK(!sbx_psk_rep_stats_in(p.work, &st) && st.queued == 3);  /* JT9 + 2 text */
    }
    for (int t = 1; t <= 400 && n <= 0; t++) {
        in.mono_s = 1000 + (uint32_t)t;
        in.unix_s = T0 + (uint32_t)t;
        n = pskrep_step(&p, &in, out, sizeof out);
    }
    CHECK(n > 16);
    if (n <= 16)
        return;
    CHECK(has_text(out, n, "Q1ABC") && has_text(out, n, "Q3ABC") && has_text(out, n, "Q4ABC"));
    CHECK(has_text(out, n, "FN31"));                            /* JT9's grid */
    CHECK(has_text(out, n, "JT9") && has_text(out, n, "PSK31") && has_text(out, n, "RTTY"));
    CHECK(!has_text(out, n, "Q9XYZ"));      /* the called station, not the sender: not spotted */
    CHECK(!has_text(out, n, "Q5ABC"));      /* no time: never queued */
}

#endif

int main(void)
{
    pure_parts();
#ifdef PSKREP_NO_LIB
    printf("test_pskrep: shackbox-modes' PC build not found (SBX_MODES_LIB): the library's parts not checked\n");
#else
    nothing_without();
    five_minutes();
    the_bytes();
    what_is_not_reported();
    station_change();
    other_modes();
    lent_only_while_active();
    start(1);                           /* what is still lent given back: none other */
    CHECK_EQ(lent, 0);
#endif
    return check_done("test_pskrep");
}
