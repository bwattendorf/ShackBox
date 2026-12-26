/* hs_tune.c: RF MODE AUTO's hand on the receiver, against a pretend radio
 * that carries requests out late, refuses some, and never while keyed. */
#include "host.h"
#include "radio.h"
#include "../app/hs_tune.c"

#define HOME 145500000u
#define SPOT 438800000u

static struct {
    uint32_t hz, want_hz;
    int mode, want_mode;
    unsigned seq;
    int pending, delay;                 /* ticks until a request is carried out */
    unsigned no_mode;                   /* RADIO_*s refused when asked (bits) */
    unsigned never;                     /* RADIO_*s radio_mode_ok says no to */
    int keyed, stuck;
    int asked, asked_keyed;
} R;
static struct hs_tune t;
static struct hs_tune_in in;
static uint32_t now;

static int mode_ok(int m, uint32_t hz) { (void)hz; return !(R.never >> m & 1); }
static int request(uint32_t hz, int m, unsigned seq, unsigned *now_seq)
{
    if (seq != R.seq)
        return 0;
    R.asked++;
    R.asked_keyed += R.keyed;
    R.want_hz = hz;
    R.want_mode = m;
    R.pending = 2;
    *now_seq = ++R.seq;
    return 1;
}
static const struct hs_tune_ops ops = { mode_ok, request };

/* the operator's dials */
static void hand_to(uint32_t hz, int m)
{
    R.want_hz = hz;
    R.want_mode = m;
    R.pending = 1;
    R.seq++;
}

static void tick(int n)
{
    for (; n > 0; n--) {
        now += 10;
        if (R.pending && !R.keyed && !--R.pending && !R.stuck && !(R.no_mode >> R.want_mode & 1)) {
            R.hz = R.want_hz;
            R.mode = R.want_mode;
        }
        in.hz = R.hz;
        in.mode = R.mode;
        in.seq = R.seq;
        in.rx = 1;
        in.keyed = R.keyed;
        hs_tune_poll(&t, &in, &ops, now);
    }
}

static void setup(unsigned modes)
{
    memset(&R, 0, sizeof R);
    memset(&in, 0, sizeof in);
    R.hz = HOME;
    R.mode = RADIO_FM;
    now = 1000;
    in.modes = modes;
    in.freq = SPOT;
    hs_tune_init(&t);
}

#define DMR_YSF_DV (HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF) | HSM_BIT(HSM_DSTAR))

/* the modes the radio was in over @ms */
static unsigned seen(int ms)
{
    unsigned s = 0;

    for (; ms > 0; ms -= 10) {
        tick(1);
        s |= 1u << R.mode;
    }
    return s;
}

static void fixed_touches_nothing(void)
{
    setup(HSM_ALL);
    tick(500);
    CHECK_EQ(R.asked, 0);
    CHECK_EQ(t.state, HST_OFF);
    CHECK_EQ(hs_tune_owned(&t), 0);
    CHECK_EQ(hs_tune_go(&t, HSM_DMR, now), -1);
    CHECK_EQ(hs_tune_tx_mode(&t, HSM_YSF), HSM_YSF);
}

static void cycles_and_back(void)
{
    unsigned s;

    setup(DMR_YSF_DV);
    in.on = 1;
    tick(40);
    CHECK_EQ(t.state, HST_RUN);
    CHECK_EQ(hs_tune_owned(&t), 1);
    CHECK_EQ(R.hz, SPOT);
    s = seen(2000);
    CHECK_EQ(s, 1u << RADIO_DV | 1u << RADIO_DMR | 1u << RADIO_YSF);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);
    CHECK_EQ(R.mode, RADIO_FM);
    CHECK_EQ(t.state, HST_OFF);
    CHECK_EQ(hs_tune_owned(&t), 0);
    /* off again before the first request was carried out: it is taken back */
    setup(DMR_YSF_DV);
    in.on = 1;
    while (!R.pending)
        tick(1);
    CHECK_EQ(R.hz, HOME);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);
    CHECK_EQ(R.mode, RADIO_FM);
    CHECK_EQ(t.state, HST_OFF);
    /* no FREQ set: where it is, only the mode */
    setup(DMR_YSF_DV);
    in.freq = 0;
    in.on = 1;
    tick(100);
    CHECK_EQ(R.hz, HOME);
    CHECK(R.mode != RADIO_FM);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.mode, RADIO_FM);
}

static void a_call_holds(void)
{
    setup(DMR_YSF_DV);
    in.on = 1;
    tick(40);
    while (R.mode != RADIO_YSF)
        tick(1);
    hs_tune_heard(&t, HSM_YSF, now);
    in.busy = 1;
    CHECK_EQ(seen(5000), 1u << RADIO_YSF);
    hs_tune_over(&t, now);
    CHECK_EQ(seen(3000), 1u << RADIO_YSF);      /* the hang time: still busy */
    in.busy = 0;
    CHECK(seen(2000) != 1u << RADIO_YSF);
    CHECK_EQ(hs_tune_tx_mode(&t, HSM_DMR), HSM_YSF);    /* called in the mode it was heard in */
    /* a decoder's sync alone keeps it a moment, before the call is known */
    while (R.mode != RADIO_DMR)
        tick(1);
    for (int i = 0; i < 20; i++) {
        in.syncs++;
        CHECK_EQ(seen(100), 1u << RADIO_DMR);
    }
    CHECK(seen(3000) != 1u << RADIO_DMR);
    /* heard as the radio was sent on: back to it */
    tick(1);
    while (R.pending == 0)
        tick(1);
    hs_tune_heard(&t, HSM_DMR, now);
    in.busy = 1;
    tick(30);
    CHECK_EQ(R.mode, RADIO_DMR);
    /* off during a call: home all the same */
    in.on = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);
    CHECK_EQ(R.mode, RADIO_FM);
}

static void never_while_keyed(void)
{
    int n;

    setup(DMR_YSF_DV);
    in.on = 1;
    tick(100);
    n = R.asked;
    R.keyed = 1;
    tick(1000);
    CHECK_EQ(R.asked, n);
    in.on = 0;                          /* switched off while on the air: home after it */
    tick(500);
    CHECK_EQ(R.asked, n);
    CHECK_EQ(t.state, HST_BACK);
    CHECK_EQ(hs_tune_owned(&t), 1);
    R.keyed = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);
    CHECK_EQ(R.mode, RADIO_FM);
    CHECK_EQ(t.state, HST_OFF);
    CHECK_EQ(R.asked_keyed, 0);
    /* AUTO asked for while keyed: waits */
    setup(DMR_YSF_DV);
    R.keyed = 1;
    in.on = 1;
    tick(300);
    CHECK_EQ(R.asked, 0);
    R.keyed = 0;
    tick(60);
    CHECK_EQ(R.hz, SPOT);
}

static void the_operator(void)
{
    int n;

    setup(DMR_YSF_DV);
    in.on = 1;
    tick(100);
    hand_to(7074000, RADIO_USB);
    tick(5);
    CHECK_EQ(t.state, HST_HAND);
    CHECK_EQ(hs_tune_owned(&t), 0);     /* theirs, and saved as theirs */
    n = R.asked;
    tick(3000);
    CHECK_EQ(R.asked, n);
    CHECK_EQ(R.hz, 7074000);
    in.on = 0;                          /* off: where they went is their newest choice */
    tick(100);
    CHECK_EQ(R.hz, 7074000);
    CHECK_EQ(R.mode, RADIO_USB);
    CHECK_EQ(t.state, HST_OFF);
    /* back by hand to the hotspot's place: AUTO goes on after 10 s */
    setup(DMR_YSF_DV);
    in.on = 1;
    tick(100);
    hand_to(7074000, RADIO_USB);
    tick(100);
    hand_to(SPOT, RADIO_DMR);
    tick(900);
    CHECK_EQ(t.state, HST_HAND);
    tick(200);
    CHECK_EQ(t.state, HST_RUN);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);               /* home is still the first */
    CHECK_EQ(R.mode, RADIO_FM);
    /* only the mode turned by hand, then off: from the hotspot's place, home */
    setup(DMR_YSF_DV);
    in.on = 1;
    tick(100);
    hand_to(SPOT, RADIO_FM);
    tick(50);
    CHECK_EQ(t.state, HST_HAND);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);
    /* the hotspot lives on the operator's own frequency: their mode stays */
    setup(DMR_YSF_DV);
    in.freq = 0;
    in.on = 1;
    tick(100);
    hand_to(HOME, RADIO_AM);
    tick(50);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.mode, RADIO_AM);
    /* tuned in the very tick of the switching off */
    setup(DMR_YSF_DV);
    in.on = 1;
    tick(100);
    in.on = 0;
    hand_to(7074000, RADIO_USB);
    tick(50);
    CHECK_EQ(R.hz, 7074000);
    CHECK_EQ(t.state, HST_OFF);
    /* a code plug channel is left alone, before and during */
    setup(DMR_YSF_DV);
    in.channel = 1;
    in.on = 1;
    tick(300);
    CHECK_EQ(R.asked, 0);
    CHECK_EQ(t.state, HST_CHANNEL);
    in.channel = 0;
    tick(60);
    CHECK_EQ(t.state, HST_RUN);
    in.channel = 1;
    tick(5);
    n = R.asked;
    tick(2000);
    CHECK_EQ(R.asked, n);
    CHECK_EQ(t.state, HST_HAND);
}

static void refused(void)
{
    /* one mode the radio does not take: left out, the others go round */
    setup(DMR_YSF_DV);
    R.no_mode = 1u << RADIO_DMR;
    in.on = 1;
    CHECK(!(seen(6000) >> RADIO_DMR & 1));
    CHECK_EQ(t.refused, HSM_BIT(HSM_DMR));
    CHECK_EQ(t.refusals, 1);
    CHECK_EQ(R.hz, SPOT);
    CHECK_EQ(hs_tune_go(&t, HSM_DMR, now), -1);
    in.on = 0;
    tick(20);
    CHECK_EQ(R.hz, HOME);
    CHECK_EQ(R.mode, RADIO_FM);
    /* none of them: the operator's back, and AUTO does not try for ever */
    setup(DMR_YSF_DV);
    R.no_mode = 1u << RADIO_DMR | 1u << RADIO_YSF | 1u << RADIO_DV;
    in.on = 1;
    tick(1500);
    CHECK_EQ(R.hz, HOME);
    CHECK_EQ(R.mode, RADIO_FM);
    CHECK_EQ(t.state, HST_NONE);
    CHECK_EQ(hs_tune_owned(&t), 0);
    {
        int n = R.asked;

        tick(2000);
        CHECK_EQ(R.asked, n);
    }
    in.on = 0;
    tick(5);
    CHECK_EQ(t.state, HST_OFF);
    /* none it could be asked for (radio_mode_ok): not moved at all */
    setup(HSM_BIT(HSM_M17));
    R.never = 1u << RADIO_M17;
    in.on = 1;
    tick(300);
    CHECK_EQ(R.asked, 0);
    CHECK_EQ(t.state, HST_NONE);
    in.modes = HSM_BIT(HSM_DMR);        /* another mode chosen: tried */
    tick(100);
    CHECK_EQ(R.mode, RADIO_DMR);
    /* the way home refused: tried HS_TUNE_TRIES times, then left */
    {
        int n = R.asked;

        R.stuck = 1;
        in.on = 0;
        tick(1000);
        CHECK_EQ(R.asked, n + HS_TUNE_TRIES);
        CHECK_EQ(t.state, HST_OFF);
    }
}

static void to_the_handheld(void)
{
    setup(DMR_YSF_DV);
    in.on = 1;
    tick(100);
    for (int m = 0; m < HSM_N; m++) {
        int r = 0, i;

        if (!(DMR_YSF_DV & HSM_BIT(m))) {
            CHECK_EQ(hs_tune_go(&t, m, now), -1);
            continue;
        }
        in.busy = 1;                    /* the call waiting is itself "busy" */
        for (i = 0; i < 30 && !(r = hs_tune_go(&t, m, now)); i++)
            tick(1);
        CHECK_EQ(r, 1);
        CHECK_EQ(R.mode, hs_tune_radio(m, 0));
        in.busy = 0;
        tick(150);
    }
    hs_tune_heard(&t, hs_auto_mode(&t.a), now);
    CHECK_EQ(hs_tune_go(&t, HSM_DMR, now), -1);         /* a call is being received */
}

/* NXDN: the operator's 9600 bit/s one stays 9600 */
static void nxdn(void)
{
    setup(HSM_BIT(HSM_NXDN));
    R.mode = RADIO_NXDN96;
    in.on = 1;
    tick(100);
    CHECK_EQ(R.mode, RADIO_NXDN96);
    for (int m = 0; m < HSM_N; m++) {
        CHECK_EQ(hs_tune_hsm(hs_tune_radio(m, 0)), m);
        CHECK_EQ(hs_tune_hsm(hs_tune_radio(m, 1)), m);
    }
    CHECK_EQ(hs_tune_hsm(RADIO_FM), -1);
    CHECK_EQ(hs_tune_radio(-1, 0), -1);
    for (int i = 0; i < HST_N; i++)
        CHECK(hs_tune_text(i)[0]);
}

/* anything at any time: never asked while keyed; once off and not touched,
 * always home */
static void any_order(void)
{
    uint32_t r = 12345;

    for (int round = 0; round < 300; round++) {
        setup(DMR_YSF_DV | HSM_BIT(HSM_M17));
        in.on = 1;
        for (int i = 0; i < 60; i++) {
            r = r * 1664525u + 1013904223u;
            switch (r >> 24 & 7) {
            case 0: R.keyed = !R.keyed; break;
            case 1: in.busy = !in.busy; break;
            case 2: hs_tune_heard(&t, (int)(r >> 16 & 7), now); break;
            case 3: hs_tune_over(&t, now); break;
            case 4: hs_tune_go(&t, (int)(r >> 16 & 7), now); break;
            case 5: in.on = !in.on; break;
            case 6: in.syncs++; break;
            }
            tick((int)(r >> 8 & 63));
        }
        in.on = 0;
        R.keyed = 0;
        tick(600);
        CHECK_EQ(R.hz, HOME);
        CHECK_EQ(R.mode, RADIO_FM);
        CHECK_EQ(t.state, HST_OFF);
        CHECK_EQ(R.asked_keyed, 0);
    }
}

int main(void)
{
    fixed_touches_nothing();
    cycles_and_back();
    a_call_holds();
    never_while_keyed();
    the_operator();
    refused();
    to_the_handheld();
    nxdn();
    any_order();
    return check_done("test_hs_tune");
}
