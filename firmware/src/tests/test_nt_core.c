/* nt_core.c and drivers/ptt_route.h: Network Terminal mode's decisions.
 * A PTT in Terminal mode never goes to the transmitter (ptt_route: every
 * edge sequence, none to RF); a talk needs every one of its conditions and
 * ends when any goes; the 3 min limit; the DMR password's card line. Call
 * signs and IDs are placeholders (W1BAW, N0CALL, 1234567). */
#include "host.h"
#include "../drivers/ptt_route.h"
#include "../app/nt_core.c"

static void good_ctx(struct nt_ctx *x, int net)
{
    memset(x, 0, sizeof *x);
    x->net = (uint8_t)net;
    x->linked = 1;
    format(x->call, sizeof x->call, "%s", "W1BAW");
    x->dmr_id = 1234567;
    x->tg = 91;
}

/* the PTT's way: what radio.c's tx_poll does with each edge, as a model
 * that counts the key-ups it would ask for */
static int rf_keyups(const int *edges, int n, int net_on)
{
    int by_ptt = 0, keyups = 0;

    for (int i = 0; i < n; i++) {
        int r = ptt_route(edges[i], net_on, by_ptt);

        if (r == PTTR_RF && edges[i] == 1) {
            by_ptt = 1;
            keyups++;
        } else if (r == PTTR_RF && edges[i] == 0) {
            by_ptt = 0;
        }
    }
    return keyups;
}

static void route(void)
{
    static const int seq[] = { 1, -1, 0, -1, 1, 0, 1, -1, -1, 0, 1, 0 };

    CHECK_EQ(ptt_route(-1, 0, 0), PTTR_NONE);
    CHECK_EQ(ptt_route(-1, 1, 0), PTTR_NONE);
    CHECK_EQ(ptt_route(1, 0, 0), PTTR_RF);
    CHECK_EQ(ptt_route(0, 0, 1), PTTR_RF);
    CHECK_EQ(ptt_route(1, 1, 0), PTTR_NET);     /* Terminal on: a press is never a key-up */
    CHECK_EQ(ptt_route(0, 1, 0), PTTR_NET);
    CHECK_EQ(ptt_route(0, 1, 1), PTTR_RF);      /* an RF transmission from before: its release ends it */
    CHECK_EQ(rf_keyups(seq, (int)(sizeof seq / sizeof seq[0]), 1), 0);
    CHECK_EQ(rf_keyups(seq, (int)(sizeof seq / sizeof seq[0]), 0), 4);
    /* every sequence of 8 edges: with Terminal on, not one key-up */
    for (int m = 0; m < 6561; m++) {            /* 3^8 */
        int e[8], v = m;

        for (int i = 0; i < 8; i++, v /= 3)
            e[i] = v % 3 - 1;
        if (rf_keyups(e, 8, 1)) {
            CHECK_EQ(m, -1);
            break;
        }
    }
    CHECK(1);
}

static void codecs(void)
{
    CHECK_EQ(nt_codec_of_net(HSN_DEXTRA), HSC_DSTAR);
    CHECK_EQ(nt_codec_of_net(HSN_DMR), HSC_AMBE2);
    CHECK_EQ(nt_codec_of_net(HSN_YSF), HSC_AMBE2);
    CHECK_EQ(nt_codec_of_net(HSN_M17), HSC_C2);
    CHECK_EQ(nt_codec_of_net(HSN_OFF), HSC_NONE);
    CHECK_EQ(nt_codec_of_net(HSN_N), HSC_NONE);
    CHECK_EQ(nt_frame_len(HSC_AMBE2), 9);
    CHECK_EQ(nt_frame_len(HSC_DSTAR), 9);
    CHECK_EQ(nt_frame_len(HSC_C2), 8);
    CHECK_EQ(nt_frame_len(HSC_NONE), 0);
    for (int w = 0; w < NTW_N; w++)
        CHECK(w == NTW_OK || nt_why_text(w)[0]);
    CHECK_STR(nt_why_text(NTW_N), "?");
}

static void may(void)
{
    struct nt_core c;
    struct nt_ctx x;

    nt_core_init(&c);
    good_ctx(&x, HSN_DMR);
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_OFF);
    c.on = 1;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_LOCKED);       /* shut at every start */
    c.unlocked = 1;
    CHECK_EQ(nt_may_talk(&c, 0, &x), NTW_TX_OFF);
    x.rf_on = 1;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_RF_BUSY);
    x.rf_on = 0;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_OK);
    x.tg = 0;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_NO_TG);        /* no default talk group */
    x.tg = 16776416;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_NO_TG);
    x.tg = 91;
    x.dmr_id = 0;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_NO_DMR_ID);
    x.dmr_id = 1234567;
    x.call[0] = 0;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_NO_CALL);
    good_ctx(&x, HSN_DMR);
    x.linked = 0;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_NO_LINK);
    good_ctx(&x, HSN_YSF);
    x.dmr_id = x.tg = 0;                                /* not needed but for DMR */
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_OK);
    x.net = HSN_M17;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_OK);
    x.net = HSN_DEXTRA;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_OK);
    x.net = HSN_OFF;
    CHECK_EQ(nt_may_talk(&c, 1, &x), NTW_NO_FORMAT);
}

static void talk(void)
{
    struct nt_core c;
    struct nt_ctx x;
    uint32_t t = 5000;

    nt_core_init(&c);
    good_ctx(&x, HSN_DMR);
    CHECK_EQ(nt_core_ptt(&c, 1, t, 1, &x), NTA_NONE);   /* off */
    CHECK_EQ(c.why, NTW_OFF);
    CHECK_EQ(c.refused, 1);
    c.on = 1;
    CHECK_EQ(nt_core_ptt(&c, 1, t, 1, &x), NTA_NONE);   /* locked */
    CHECK_EQ(c.why, NTW_LOCKED);
    CHECK_EQ(nt_core_ptt(&c, 0, t, 1, &x), NTA_NONE);   /* the release of a refused press: nothing */
    c.unlocked = 1;
    CHECK_EQ(nt_core_ptt(&c, 1, t, 1, &x), NTA_START);
    CHECK_EQ(c.talking, 1);
    CHECK_EQ(c.why, NTW_OK);
    CHECK_EQ(nt_core_ptt(&c, 1, t + 10, 1, &x), NTA_NONE);  /* pressed again: still one talk */
    CHECK_EQ(c.talks, 1);
    for (uint32_t ms = 20; ms < 5000; ms += 20) {
        nt_core_mic(&c, t + ms);
        CHECK_EQ(nt_core_tick(&c, t + ms, 1, &x), NTA_NONE);
    }
    CHECK_EQ(nt_core_ptt(&c, 0, t + 5000, 1, &x), NTA_STOP);
    CHECK_EQ(c.talking, 0);
    CHECK_EQ(nt_core_tick(&c, t + 6000, 1, &x), NTA_NONE);

    /* the 3 min limit */
    t = 100000;
    CHECK_EQ(nt_core_ptt(&c, 1, t, 1, &x), NTA_START);
    for (uint32_t ms = 0; ms < NT_TALK_MAX_MS; ms += 100) {
        nt_core_mic(&c, t + ms);
        if (nt_core_tick(&c, t + ms, 1, &x) != NTA_NONE) {
            CHECK_EQ(ms, -1);
            break;
        }
    }
    nt_core_mic(&c, t + NT_TALK_MAX_MS);
    CHECK_EQ(nt_core_tick(&c, t + NT_TALK_MAX_MS, 1, &x), NTA_STOP);
    CHECK_EQ(c.why, NTW_TIMEOUT);
    CHECK_EQ(c.timeouts, 1);
    CHECK_EQ(nt_core_ptt(&c, 0, t + NT_TALK_MAX_MS + 5, 1, &x), NTA_NONE);     /* already over */

    /* each condition gone ends the talk */
    {
        static const int whys[] = { NTW_TX_OFF, NTW_NO_LINK, NTW_OFF, NTW_LOCKED, NTW_NO_MIC, NTW_RF_BUSY };

        for (int k = 0; k < 6; k++) {
            int tx = 1;

            c.on = c.unlocked = 1;
            good_ctx(&x, HSN_M17);
            t += 1000000;
            CHECK_EQ(nt_core_ptt(&c, 1, t, 1, &x), NTA_START);
            nt_core_mic(&c, t + 100);
            CHECK_EQ(nt_core_tick(&c, t + 100, 1, &x), NTA_NONE);
            switch (whys[k]) {
            case NTW_TX_OFF: tx = 0; break;
            case NTW_NO_LINK: x.linked = 0; break;
            case NTW_OFF: c.on = 0; break;
            case NTW_LOCKED: c.unlocked = 0; break;
            case NTW_RF_BUSY: x.rf_on = 1; break;
            }
            CHECK_EQ(nt_core_tick(&c, whys[k] == NTW_NO_MIC ? t + 100 + NT_NO_MIC_MS : t + 120, tx, &x), NTA_STOP);
            CHECK_EQ(c.why, whys[k]);
            CHECK_EQ(c.talking, 0);
        }
    }
    /* Transmit OFF: refused at the press */
    c.on = c.unlocked = 1;
    good_ctx(&x, HSN_YSF);
    CHECK_EQ(nt_core_ptt(&c, 1, t + 5, 0, &x), NTA_NONE);
    CHECK_EQ(c.why, NTW_TX_OFF);
}

static void card(void)
{
    static struct nt_pass pw[NT_PASS_MAX];
    static const char a[] = "# ShackBox hotspot\r\nOTHER=1\r\n  DMR_PASSWORD = s3cret-Test \r\n";
    static const char b[] = "DMR_PASSWORD=first\nDMR_PASSWORD=second";
    static const char c[] = "DMR_PASSWORDX=no\nDMR_PASS=no\n#DMR_PASSWORD=no\n";
    static const char d[] = "DMR_PASSWORD=0123456789012345678901234\n";        /* 25: too long for 24 */
    static const char e[] = "DMR_PASSWORD=tab\there\n";
    static const char f[] = "DMR_PASSWORD=\n";

    static const char g[] = "DMR_PASSWORD=any\nDMR_PASSWORD@Master.Example.net = one\r\n"
                            "DMR_PASSWORD@tgif.example.net=two\nDMR_PASSWORD@=no\nDMR_PASSWORD@bad.example.net=tab\there\n";
#define N(t) nt_card_pass(t, (int)strlen(t), pw, NT_PASS_MAX)

    CHECK_EQ(N(a), 1);
    CHECK_STR(nt_pass_for(pw, 1, ""), "s3cret-Test");   /* the spaces around it skipped */
    CHECK(!nt_pass_for(pw, 1, "x.example.net"));        /* it names no server: hs_pass.c says whose it is */
    CHECK_EQ(N(b), 1);
    CHECK_STR(nt_pass_for(pw, 1, ""), "second");        /* the last line wins; no newline at the end */
    CHECK_EQ(N(c), 0);
    CHECK(!nt_pass_for(pw, 0, "x.example.net"));
    CHECK_EQ(N(d), 1);                                  /* too long: no login, not SETUP's password instead */
    CHECK_STR(nt_pass_for(pw, 1, ""), "");
    CHECK_EQ(N(e), 1);
    CHECK_STR(nt_pass_for(pw, 1, ""), "");
    CHECK_EQ(N(f), 0);
    CHECK_EQ(nt_card_pass("", 0, pw, NT_PASS_MAX), 0);
    CHECK_EQ(nt_card_pass(a, 10, pw, NT_PASS_MAX), 0);  /* only @n bytes read */
    /* a password per server: no server is sent another's */
    CHECK_EQ(N(g), 4);
    CHECK_STR(nt_pass_for(pw, 4, "master.example.NET"), "one");
    CHECK_STR(nt_pass_for(pw, 4, "tgif.example.net"), "two");
    CHECK_STR(nt_pass_for(pw, 4, ""), "any");
    CHECK(!nt_pass_for(pw, 4, "other.example.net"));    /* never the general one: it was not written for it */
    CHECK(!nt_pass_for(pw, 4, "tgif.example.net.evil"));
    CHECK(!nt_pass_for(pw, 4, "tgif.example"));
    CHECK_STR(nt_pass_for(pw, 4, "bad.example.net"), "");       /* its own line is bad: not the general one */
    CHECK_EQ(nt_card_pass(g, (int)strlen(g), pw, 2), 2);        /* never past @max */
    CHECK_STR(pw[2].host, "tgif.example.net");                  /* (what was there before) */
#undef N
}

/* a password changed in HOTSPOT.TXT (#267): every other line stays */
static void card_put(void)
{
    static const char f[] = "# my notes\r\nNET2=YSF,1.2.3.4\r\nDMR_PASSWORD@a.net=one1\r\n"
                            "DMR_PASSWORD=plain\r\nDMR_PASSWORD@b.net=two2\r\nDMR_PASSWORD@A.net=again\r\nlast, no end";
    char o[400], small[40];
    int n;

#define PUT(t, h, w) (n = nt_card_pass_put(t, (int)strlen(t), h, w, o, sizeof o))
    CHECK(PUT(f, "A.NET", "new = #1") > 0);
    CHECK_EQ(n, (int)strlen(o));
    CHECK(!strcmp(o, "# my notes\r\nNET2=YSF,1.2.3.4\r\nDMR_PASSWORD@a.net=new = #1\r\n"
                     "DMR_PASSWORD=plain\r\nDMR_PASSWORD@b.net=two2\r\nlast, no end"));
    CHECK(PUT(f, "c.net", "three") > 0);        /* a new server: a line of its own, the last */
    CHECK(!strncmp(o, f, strlen(f)) && !strcmp(o + strlen(f), "\r\nDMR_PASSWORD@c.net=three\r\n"));
    CHECK(PUT(f, "b.net", "") > 0);             /* taken out */
    CHECK(!strcmp(o, "# my notes\r\nNET2=YSF,1.2.3.4\r\nDMR_PASSWORD@a.net=one1\r\n"
                     "DMR_PASSWORD=plain\r\nDMR_PASSWORD@A.net=again\r\nlast, no end"));
    CHECK(PUT("", "c.net", "three") > 0);
    CHECK(!strcmp(o, "DMR_PASSWORD@c.net=three\r\n"));
    CHECK(PUT("x=1\n", "c.net", "three") > 0);  /* the file's own line ends */
    CHECK(!strcmp(o, "x=1\nDMR_PASSWORD@c.net=three\n"));
    /* not written: what could not be read back as typed, or does not fit */
    CHECK_EQ(PUT(f, "", "pass"), -1);
    CHECK_EQ(PUT(f, "a b", "pass"), -1);
    CHECK_EQ(PUT(f, "a=b", "pass"), -1);
    CHECK_EQ(PUT(f, "c.net", " spaces "), -1);
    CHECK_EQ(PUT(f, "c.net", "two\nlines"), -1);
    CHECK_EQ(PUT(f, "c.net", "123456789012345678901234"), -1);
    CHECK_EQ(o[0], 0);
    CHECK_EQ(PUT(f, "a234567890123456789012345678901234567890", "pass"), -1);
    CHECK_EQ(nt_card_pass_put(f, (int)strlen(f), "a.net", "pass", small, sizeof small), -1);
    CHECK_EQ(small[0], 0);
#undef PUT
}

int main(void)
{
    route();
    codecs();
    may();
    talk();
    card();
    card_put();
    return check_done("test_nt_core");
}
