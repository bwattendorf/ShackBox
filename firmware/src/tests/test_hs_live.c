/* DV GW > LIVE, the pure part (app/hs_live.c): the mode key shows and sets
 * only what LINK, TERM, RELAY and RF TX are, START is refused for the first
 * thing missing, and the calls come in one list. Calls are made up. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "hs_live.h"
#include "hs_set.h"
#include "radio.h"

static struct settings s;
static struct hsl_radio r;
static struct hs_heard_list l;
static struct hs_status st;
static struct hsl_row row[HSL_ROWS];

static int all_taken(int mode, uint32_t hz) { (void)mode; return hz == 433650000; }

static int band_ok;
static int band(int mode, uint32_t hz) { (void)mode; (void)hz; return band_ok; }

static void good(void)
{
    memset(&s, 0, sizeof s);
    s.hsx_net = HSN_DMR;
    s.hsx_tx_mode = HSM_DMR;
    s.hsx_rf_modes = HSM_BIT(HSM_DMR);
    s.hsx_rx_hz = 433650000;
    memset(&r, 0, sizeof r);
    r.started = r.enabled = r.unlocked = r.fm_unlocked = r.call_ok = 1;
    r.takes = all_taken;
    r.shut = band;
    band_ok = 0;
}

static int need(int *sub) { return hsl_need(&s, &r, sub); }

static void modes(void)
{
    good();
    CHECK_EQ(hsl_mode_of(&s, 0, 0, 0), HSL_RADIO);
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 1), HSL_TERMINAL);
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 0), HSL_OTHER);      /* only listening */
    CHECK_EQ(hsl_mode_of(&s, HS_LIVE_BOTH, 1, 0), HSL_HOTSPOT);     /* START's: nothing of it in the settings */
    CHECK_EQ(hsl_mode_of(&s, HS_LIVE_BOTH, 1, 1), HSL_OTHER);
    CHECK_EQ(hsl_mode_of(&s, HS_LIVE_RF_TX, 1, 1), HSL_OTHER);
    CHECK_EQ(hsl_mode_of(&s, HS_LIVE_RF_TX, 1, 0), HSL_OTHER);      /* RELAY turned off in SETUP since */
    CHECK_EQ(hsl_mode_of(&s, HS_LIVE_RELAY, 1, 0), HSL_OTHER);
    for (int v = 0; v < 16; v++) {      /* each of the two: START's bit, or the saved byte exactly 1 */
        static const uint8_t byte[] = { 0, 1, 2, 255 };

        s.hsx_relay = byte[v & 3];
        s.hsx_rf_tx = byte[v >> 2];
        for (int live = 0; live <= HS_LIVE_BOTH; live++) {
            CHECK_EQ(hsl_on(&s, live, HS_LIVE_RELAY), (live & 1) || (v & 3) == 1);
            CHECK_EQ(hsl_on(&s, live, HS_LIVE_RF_TX), (live & 2) || v >> 2 == 1);
        }
    }
    s.hsx_relay = s.hsx_rf_tx = 0;
    /* the same switches set by hand in SETUP */
    s.hsx_relay = s.hsx_rf_tx = 1;
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 0), HSL_HOTSPOT);
    /* ... and left on with LINK off (a power-on): RADIO, not HOTSPOT */
    CHECK_EQ(hsl_mode_of(&s, 0, 0, 0), HSL_RADIO);
    /* never TERMINAL ("nothing on the air") while a call may go on the air */
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 1), HSL_OTHER);
    s.hsx_relay = 0;
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 1), HSL_OTHER);
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 0), HSL_OTHER);
    /* RADIO and TERMINAL leave neither on, whatever byte was there */
    for (int v = 0; v < 4; v++) {
        s.hsx_relay = (uint8_t)(v & 1 ? 1 : 0);
        s.hsx_rf_tx = (uint8_t)(v & 2 ? 255 : 0);
        CHECK_EQ(hsl_air_off(&s), v != 0);
        CHECK(!s.hsx_relay && !s.hsx_rf_tx);
    }
    /* a byte that is not exactly 1 is OFF everywhere (hs_set_cfg) */
    s.hsx_relay = s.hsx_rf_tx = 2;
    CHECK_EQ(hsl_mode_of(&s, 0, 1, 0), HSL_OTHER);
}

static void needs(void)
{
    struct settings was;
    int sub;

    good();
    was = s;
    CHECK_EQ(need(&sub), HSL_OK);
    CHECK(!memcmp(&was, &s, sizeof s));                 /* asked, nothing set */
    r.started = 0; CHECK_EQ(need(&sub), HSL_N_TASK); good();
    r.scout = 1; CHECK_EQ(need(&sub), HSL_N_SCOUT); good();
    r.ptt_taken = 1; CHECK_EQ(need(&sub), HSL_N_PTT); good();
    r.call_ok = 0; CHECK_EQ(need(&sub), HSL_N_CALL); good();
    r.unlocked = 0; CHECK_EQ(need(&sub), HSL_N_ROUTE); CHECK_EQ(sub, HSW_TX_LOCKED); good();
    s.hsx_rf_modes = HSM_BIT(HSM_YSF); CHECK_EQ(need(&sub), HSL_N_ROUTE); CHECK_EQ(sub, HSW_MODE_OFF); good();
    s.hsx_net = HSN_M17; CHECK_EQ(need(&sub), HSL_N_ROUTE); CHECK_EQ(sub, HSW_CODEC); good();
    r.enabled = 0; CHECK_EQ(need(&sub), HSL_N_TX_OFF); good();
    r.enabled = 2; CHECK_EQ(need(&sub), HSL_N_TX_OFF); good();
    s.hsx_rx_hz = 0; CHECK_EQ(need(&sub), HSL_N_FREQ); good();
    band_ok = 7; CHECK_EQ(need(&sub), HSL_N_BAND); CHECK_EQ(sub, 7); good();    /* the band plan or the class */
    s.hsx_rx_hz = 433000000; CHECK_EQ(need(&sub), HSL_N_TUNE); good();
    r.lacks = HSM_BIT(HSM_DMR); CHECK_EQ(need(&sub), HSL_N_ID); CHECK_EQ(sub, HSM_DMR); good();
    r.lacks = HSM_BIT(HSM_P25); CHECK_EQ(need(&sub), HSL_OK); good();    /* another mode's */
    /* plain FM has its own lock and needs the call */
    s.hsx_tx_mode = HSM_FM, s.hsx_xcode = HSX_XCODE_ON, s.hsx_rf_modes |= HSM_BIT(HSM_FM);
    CHECK_EQ(need(&sub), HSL_OK);
    CHECK_EQ(hsl_radio_mode(&s, 0), RADIO_FM);
    r.fm_unlocked = 0;
    CHECK_EQ(need(&sub), HSL_N_ROUTE);
    good();
    CHECK_EQ(hsl_radio_mode(&s, 0), RADIO_DMR);
    s.hsx_tx_mode = HSM_NXDN;
    CHECK_EQ(hsl_radio_mode(&s, 0), RADIO_NXDN48);
    CHECK_EQ(hsl_radio_mode(&s, 1), RADIO_NXDN96);
}

static int has(const char *s, const char *w)
{
    for (; *s; s++)
        if (!strncmp(s, w, strlen(w)))
            return 1;
    return 0;
}

/* the question's lines, and that every value shown makes another text */
static void asked(void)
{
    char a[HSL_ASKED], b[HSL_ASKED], t[64];

    good();
    format(s.hsx_host, sizeof s.hsx_host, "%s", "master.example.net");
    format(s.hsx_pass, sizeof s.hsx_pass, "%s", "not-this");
    s.hsx_tg = 91;
    hsl_asked(&s, a, sizeof a);
    CHECK_STR(hsl_line(a, HSL_A_NET, t, sizeof t), "DMR  TG 91  master.example.net");
    CHECK_STR(hsl_line(a, HSL_A_FREQ, t, sizeof t), "433.650000 MHz");
    CHECK_STR(hsl_line(a, HSL_A_MODE, t, sizeof t), "DMR");
    CHECK(has(hsl_line(a, HSL_A_POWER, t, sizeof t), "%"));
    CHECK(has(hsl_line(a, HSL_A_TOT, t, sizeof t), " min"));
    CHECK(!has(a, "not-this"));
    for (int i = 0; i < 7; i++) {
        struct settings was = s;

        switch (i) {
        case 0: s.hsx_rx_hz += 1; break;
        case 1: s.hsx_tx_mode = HSM_YSF; break;
        case 2: s.hsx_tx_pct = s.hsx_tx_pct == 10 ? 20 : 10; break;
        case 3: s.hsx_tot_min = 1; break;
        case 4: s.hsx_net = HSN_YSF; break;
        case 5: s.hsx_tg = 92; break;
        case 6: s.hsx_host[0] = 'n'; break;
        }
        hsl_asked(&s, b, sizeof b);
        if (!strcmp(a, b))
            printf("%d: the same text\n", i);
        CHECK(strcmp(a, b) != 0);
        s = was;
    }
    /* the longest there is fits; nothing set at all is still five lines */
    memset(s.hsx_host, 'w', sizeof s.hsx_host - 1);
    s.hsx_tg = HSX_TG_PRIVATE | 16776415;
    s.hsx_tx_mode = HSM_DSTAR;
    hsl_asked(&s, a, sizeof a);
    CHECK(has(hsl_line(a, HSL_A_TOT, t, sizeof t), " min"));
    memset(&s, 0, sizeof s);
    hsl_asked(&s, a, sizeof a);
    CHECK_STR(hsl_line(a, HSL_A_FREQ, t, sizeof t), "(none)");
}

static void heard(int i, const char *call, uint32_t id, uint32_t at, int on)
{
    struct hs_heard *h = &l.h[i];

    memset(h, 0, sizeof *h);
    format(h->call, sizeof h->call, "%s", call);
    h->id = id;
    h->dst = 91;
    h->group = 1;
    h->mode = HSM_DMR;
    h->side = HS_SIDE_NET;
    h->active = (uint8_t)on;
    h->start_s = at - 5;
    h->last_s = at;
    l.n = i + 1;
}

static void dstar(struct hs_call *c, const char *my, uint32_t start_s, uint32_t dur_s, int on)
{
    memset(c, 0, sizeof *c);
    format(c->my, sizeof c->my, "%s", my);
    format(c->ur, sizeof c->ur, "%s", "CQCQCQ");
    c->start_ms = start_s * 1000;
    c->dur_ms = dur_s * 1000;
    c->active = on;
}

static void rows(void)
{
    char t[16];
    int n;

    memset(&st, 0, sizeof st);
    memset(&l, 0, sizeof l);
    CHECK_EQ(hsl_rows(&l, &st, row, HSL_ROWS), 0);
    heard(0, "N0AAAA", 0, 200, 0);
    heard(1, "", 1234567, 100, 0);
    l.h[0].pos_src = HSP_SENT;
    l.h[0].lat_e6 = 40000000;
    dstar(&st.last, "N0CALL", 90, 60, 0);
    st.have_last = 1;
    st.recent[0] = st.last;             /* over: the same call in both */
    st.recent_n = 1;
    n = hsl_rows(&l, &st, row, HSL_ROWS);
    CHECK_EQ(n, 3);
    CHECK_STR(row[0].call, "N0AAAA");
    CHECK_STR(row[0].to, "TG 91");
    CHECK_EQ(row[0].placed, HSL_P_OWN);
    CHECK_STR(row[1].call, "N0CALL");
    CHECK_STR(row[1].to, "CQCQCQ");
    CHECK_EQ(row[1].placed, HSL_P_PREFIX);
    CHECK_EQ(row[2].id, 1234567);
    CHECK_EQ(row[2].placed, HSL_P_NONE);                /* an ID alone: no place invented */
    /* who is on now is first, however old its start */
    dstar(&st.last, "N0BBBB", 50, 20, 1);
    n = hsl_rows(&l, &st, row, HSL_ROWS);
    CHECK_EQ(n, 4);
    CHECK_STR(row[0].call, "N0BBBB");
    CHECK(row[0].active);
    /* never past @max, and then the newest ones */
    n = hsl_rows(&l, &st, row, 2);
    CHECK_EQ(n, 2);
    CHECK_STR(row[1].call, "N0AAAA");
    for (int i = 0; i < HS_HEARD_N; i++)
        heard(i, "N0CCCC", (uint32_t)(i + 1), 1000 - (uint32_t)i, 0);
    CHECK_EQ(hsl_rows(&l, &st, row, HSL_ROWS), HSL_ROWS);
    CHECK_EQ(row[1].id, 1);
    CHECK_EQ(row[HSL_ROWS - 1].id, HSL_ROWS - 1);
    CHECK(hsl_same(&row[1], &row[1]) && !hsl_same(&row[1], &row[2]));

    row[0].start_s = 100, row[0].last_s = 175, row[0].active = 0;
    hsl_talk_text(&row[0], 500, t, sizeof t); CHECK_STR(t, "1:15");
    hsl_ago_text(&row[0], 184, t, sizeof t); CHECK_STR(t, "9 s");
    hsl_ago_text(&row[0], 500, t, sizeof t); CHECK_STR(t, "5 m");
    hsl_ago_text(&row[0], 175 + 7200, t, sizeof t); CHECK_STR(t, "2 h");
    hsl_ago_text(&row[0], 100, t, sizeof t); CHECK_STR(t, "0 s");
    row[0].active = 1;
    hsl_talk_text(&row[0], 130, t, sizeof t); CHECK_STR(t, "0:30");
}

int main(void)
{
    char t[8];

    modes();
    needs();
    asked();
    rows();
    CHECK_STR(hsl_line("one\ntwo\nthree", 1, t, sizeof t), "two");
    CHECK_STR(hsl_line("one\ntwo\nthree", 2, t, 4), "thr");
    CHECK_STR(hsl_line("one\ntwo\nthree", 3, t, sizeof t), "");
    return check_done("hs_live");
}
