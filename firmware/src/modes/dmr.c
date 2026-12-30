/* DMR on the ARM: the receiver that was the SHARC's (dsp/dv/rx_dmr.c,
 * as OpenDMR's dmr_soft.c follows calls) and a transmitter.
 *
 * Receiving: the discriminator at 24 kHz into dmr_demod.c (the bursts of
 * the TDMA time line), dmr_l2.c their fields. Which calls are played,
 * without data, through SET > DV Modes' filters (dv_filter.h: colour code,
 * timeslot, talk group; all "any" by default):
 *   - a call on a timeslot starts with its voice LC header, an embedded
 *     LC, or a voice burst A (its sync): the first one starting is
 *     played, the other timeslot's calls are not until it is over;
 *   - its voice bursts are followed through the superframe (A with its
 *     sync, then B - F by their EMB); two bad EMBs in a row, or an A
 *     without its sync that does not look like a voice burst, lose it;
 *   - the call is over with its terminator, or with no voice burst for
 *     CALL_TIMEOUT (LOST_TIMEOUT once its superframe is lost).
 * Each voice burst's three AMBE+2 frames go two ways, by two rules:
 *   - the radio's own speaker (modes.h dv_voice, codec 1): at once, unless
 *     the call is known to be encrypted (the LC's privacy bit, or a PI
 *     header): then nothing more of it, to its end. A call that has not said
 *     anything yet is played, a weak one too;
 *   - the hotspot (dv_call.h dv_call_relay: to a network, converted): only
 *     once the call's own data say its voice is clear. Its voice LC header
 *     says so before the first frame: no delay. Joined late, or its header
 *     lost: the embedded LC of its first superframe, whole with burst E; the
 *     frames until then are held, the last 360 ms of them, and given as fast
 *     as they are taken after. Whether the speaker plays has no part in it.
 * What a call said, "clear", does not count for the voice after a break (its
 * place in the superframe lost, a data burst): that may be another's, whose
 * end or start was not received, and has to say it again: a whole LC, or one with
 * more errors than its code corrects that is still plainly the LC that said
 * it before (dmr_emb_lc_like: a weak call would not be passed on). A terminator
 * can say "encrypted", not "clear": its call's voice is over. The PI bit of
 * the EMB is not looked at: the standard now gives it another meaning.
 *
 * Transmitting: a mobile's direct call (MS sourced syncs, as a DMR
 * simplex radio sends), timeslot TX_TS, colour code TX_CC, a group call
 * from TX_SRC to TX_DST: the transmit audio at 8 kHz through the AMBE+2
 * encoder (vocoder/ambe_enc.c) a 20 ms frame at a time, the frames through
 * a small queue to the bursts; first VOICE_HEADERS voice LC headers, then
 * voice superframes (A with its sync, B - E the embedded LC, F a null
 * one). A burst every 60 ms: in its 30 ms slot 12 symbols of guard time
 * and its 132 symbols, the other slot nothing (the frequency at 0); the
 * carrier stays on (the SHARC's FM). The symbols through txmod.c's root
 * raised cosine 0.2, 648 Hz a unit (+-1944 Hz), at 24 kHz. The end
 * (tx_stop(), as dmr_soft.c): the audio no longer encoded, the frames
 * queued sent, the superframe finished with silence (to its F), then the
 * terminator with LC. */
#include <string.h>
#include "modes.h"
#include "dmr.h"
#include "dmr_demod.h"
#include "dmr_l2.h"
#include "dv_call.h"
#include "dv_filter.h"
#include "txmod.h"
#include "ambe.h"
#include "settings.h"
#include "dv_area.h"
#include "dv_tx.h"
#include "dv_feed.h"
#include "dmr_rpt.h"
#include "dmr_rptx.h"

#define RATE LINK_RATE
#define CALL_TIMEOUT (400 * (RATE / 1000))     /* samples */
#define LOST_TIMEOUT (150 * (RATE / 1000))
#define DMR_PI_MASK 0x6969      /* the PI header's CRC mask (ETSI TS 102 361-1 B.3.12) */
#define A_MSE_MAX 77            /* an A without its SYNC taken when its
                                   symbols fit under 0.30 level^2 */

struct dmr_stats dmr_stats;

/* ---- receiving ---- */

#define ALSO_N 5                /* a talker alias's four blocks and a position */

struct slot {
    int active;                 /* a call followed */
    int pos;                    /* the last voice burst's place in the superframe: 0 A .. 5 F; -1 none */
    int bad_emb;                /* bursts in a row without a good EMB */
    int cc;                     /* the voice's colour code; -1 not yet */
    dmr_emb_lc emb;
    uint32_t last;              /* the last voice burst or header (now) */
    int crypt;                  /* the call: 1 encrypted (to its end), 0 said to be clear, -1 not said */
    int voiced;                 /* a voice burst of it is in */
    int odd;                    /* the burst before: no good EMB, and it does not look like voice */
    int ids, group, ids_cc;     /* its LC is in: whose it is */
    uint32_t src, dst;
    int known;                  /* clear_lc: the last LC received whole that said clear (any call's) */
    uint8_t clear_lc[9];
    /* said to be clear, and then a burst's fragment of the embedded LC that
     * is not clear_lc's: held again from there until its LC is whole */
    int sus;                            /* 1 since a burst of this superframe, 2 longer */
    int sus_priv;                       /* and it looked like clear_lc's with the privacy bit */
    dmr_emb_cmp cmp[1 + ALSO_N];        /* this superframe's fragments against clear_lc and also[] */
    uint8_t also[ALSO_N][9], pend[ALSO_N][9];   /* what the call sends in clear_lc's place now and then (a
                                                   talker alias, a position); pend: seen, not yet known as its */
    int also_n, pend_n;
    int also_run, also_max;             /* superframes since its LC; the most that ever were between two of them */
    /* a call whose LC's place holds something that is no LC, the same in
     * every superframe. Only a call whose voice follows its headers burst for
     * burst, from its first superframe on: nobody else can have sent it */
    int chain;                          /* its headers, one straight after the other; the last one's burst */
    uint32_t hdr_n;
    enum { OWN_NO, OWN_1ST, OWN_2ND, OWN_KNOWN } own;   /* the superframe it is in, or: it is known */
    uint8_t own_f[4][4], own_lcss[5];   /* its bursts B to E, F */
    int own_n;                          /* those in so far */
    dmr_emb_cmp own_cmp;                /* this superframe's against them */
};

#define HOLD_N 36               /* the frames held at most: two superframes, for a call that said it is clear */
#define HOLD_NEW 18             /* ... and one, for a call that has not yet */
#define HOLD_STEP 6             /* given at most with one burst, 3 of them its own: the transcoder's time */
#define HOLD_CUT 12             /* ... of a call that is over, when the next one starts: the rest is not sent */
#define HOLD_EACH (RATE / 100)  /* a frame of one that is over goes out each 10 ms: twice as fast as they came */
/* for the hotspot, the timeslot played's: @n frames, the first @ok of them of
 * a call said to be clear */
static struct { uint8_t f[HOLD_N][DMR_AMBE_BYTES]; int rd, n, ok; } held;

static dmr_demod *const dmd = &dv_area.dmr.demod;     /* dv_area.h */
static struct slot slots[2];
static int playing;             /* the timeslot played; -1 none */
static int closing;             /* its call is over, what is held of it still goes out: from close_t on */
static uint32_t close_t;
static int phase;               /* the timeslot of burst n: (n + phase) & 1 */
static uint32_t burst_n;
static uint32_t now;            /* samples since the start */

static void held_drop(void)
{
    held.n = held.ok = 0;
}

/* up to @max of the held frames to the hotspot: only of a call said to be clear */
static void held_out(int max)
{
    while (held.ok > 0 && max-- > 0) {
        dv_call_relay(1, held.f[held.rd], DMR_AMBE_BYTES);
        held.rd = (held.rd + 1) % HOLD_N;
        held.n--;
        held.ok--;
    }
}

/* the call played is over; @max of what is still held of it goes out, no more */
static void play_end(int max)
{
    held_out(max);
    held_drop();
    playing = -1;
    closing = 0;
    dv_call_end();
}

static void call_end(int ts)
{
    slots[ts].active = 0;
    slots[ts].pos = -1;
    if (playing == ts) {
        if (slots[ts].crypt)
            held.n = slots[ts].crypt > 0 ? 0 : held.ok;
        held.ok = held.n;
        if (held.n <= HOLD_STEP) {
            play_end(HOLD_STEP);
        } else {                /* converted all at once they would keep the receiver waiting */
            closing = 1;
            close_t = now;
        }
    }
}

static void cmp_reset(struct slot *s)
{
    for (int i = 0; i <= ALSO_N; i++)
        dmr_emb_cmp_reset(&s->cmp[i]);
}

static void call_start(int ts)
{
    struct slot *s = &slots[ts];

    s->last = now;
    if (!s->active) {
        if (closing)
            play_end(HOLD_CUT);
        s->active = 1;
        s->crypt = -1;
        s->voiced = s->ids = s->sus = s->pend_n = s->also_run = 0;
        s->own = OWN_NO;
        cmp_reset(s);
        dmr_emb_lc_reset(&s->emb);
        dmr_stats.calls++;
        if (playing < 0 && !dvf_dmr_tg_on(&dv_filter)) {   /* else: its LC first */
            playing = ts;
            held_drop();
            dvf_heard_pass(DVF_DMR, 1);
            dv_call_begin(DV_MODE_DMR);
        }
    }
}

/* the voice from here on may be another call's: "clear" has to be said again */
static void doubt(int ts)
{
    if (slots[ts].crypt == 0) {
        if (playing == ts)
            held.ok = held.n;           /* the clear call's still */
        slots[ts].crypt = -1;
    }
    slots[ts].sus = slots[ts].pend_n = slots[ts].also_run = 0;
    slots[ts].own = OWN_NO;
    cmp_reset(&slots[ts]);
    dmr_emb_lc_reset(&slots[ts].emb);
    if (playing == ts && slots[ts].crypt < 0)
        held.n = held.ok;
}

static void show_ids(int ts)
{
    const struct slot *s = &slots[ts];

    dv_call_ids((s->group ? DV_F_GROUP : 0) | (s->crypt == 1 ? DV_F_CRYPT : 0), s->src, s->dst, ts + 1, s->ids_cc);
}

/* an LC of timeslot ts's call (a voice LC header, or the embedded LC):
 * heard; with a talk group filter, the call played from now if it is to
 * that group, or no longer if not; shown, when it is the call played */
static void call_lc(int ts, const uint8_t *lc, int cc)
{
    struct slot *s = &slots[ts];
    dmr_lc_t l;
    int group, priv = dmr_lc_privacy(lc);

    if (priv > 0 || (priv == 0 && s->crypt < 0))
        s->crypt = priv;
    if (priv == 0) {
        s->own = OWN_NO;                /* it does send its LC */
        if (!s->known || memcmp(s->clear_lc, lc, sizeof s->clear_lc)) {
            memcpy(s->clear_lc, lc, sizeof s->clear_lc);
            s->known = 1;
            s->also_n = s->pend_n = s->also_max = 0;    /* another's */
        } else if (s->also_run > s->also_max) {
            s->also_max = s->also_run;
        }
        s->also_run = 0;
        for (int i = 0; i < s->pend_n; i++) {
            memmove(s->also[1], s->also[0], sizeof s->also - sizeof s->also[0]);
            memcpy(s->also[0], s->pend[i], sizeof s->also[0]);
            s->also_n += s->also_n < ALSO_N;
        }
        s->pend_n = 0;
    } else if (priv < 0 && s->pend_n < ALSO_N) {
        int seen = 0;

        for (int i = 0; i < s->also_n; i++)
            seen |= !memcmp(s->also[i], lc, sizeof s->also[0]);
        for (int i = 0; i < s->pend_n; i++)
            seen |= !memcmp(s->pend[i], lc, sizeof s->pend[0]);
        if (!seen)
            memcpy(s->pend[s->pend_n++], lc, sizeof s->pend[0]);
    }
    if (priv >= 0)
        s->sus = 0;
    dmr_lc_parse(lc, &l);
    if (l.flco != DMR_FLCO_GROUP && l.flco != DMR_FLCO_UNIT)
        return;                 /* not a voice call's LC */
    group = l.flco == DMR_FLCO_GROUP;
    dvf_heard_ids(DVF_DMR, group, l.src, l.dst);
    if (dvf_dmr_tg_on(&dv_filter)) {
        if (!dvf_dmr_lc_ok(&dv_filter, group, l.dst)) {
            dvf_heard_pass(DVF_DMR, 0);
            if (!group)         /* not played, not shown: but it may be for us */
                dv_call_page(DV_MODE_DMR, s->crypt == 1 ? DV_F_CRYPT : 0, l.src, l.dst);
            if (playing == ts) {
                playing = -1;
                held_drop();
                dv_call_end();
            }
            return;
        }
        if (playing < 0 && s->active) {
            playing = ts;
            held_drop();
            dvf_heard_pass(DVF_DMR, 1);
            dv_call_begin(DV_MODE_DMR);
        }
    }
    if (playing >= 0 && playing != ts && slots[playing].crypt == 1 && s->crypt == 0 && s->active) {
        playing = ts;           /* the other timeslot's call, encrypted, gives way to a clear one */
        held_drop();
        dv_call_end();
        dvf_heard_pass(DVF_DMR, 1);
        dv_call_begin(DV_MODE_DMR);
    }
    s->ids = 1;
    s->group = group;
    s->ids_cc = cc;
    s->src = l.src;
    s->dst = l.dst;
    if (playing == ts)
        show_ids(ts);
    else if (!group)            /* the other timeslot's, not shown: it may be for us */
        dv_call_page(DV_MODE_DMR, s->crypt == 1 ? DV_F_CRYPT : 0, l.src, l.dst);
}

#define OWN_WRONG 4             /* bits of the 128 that may differ from the superframe before for that */

/* fragment @k (0 to 3: bursts B to E, 4: F, which has none) of the embedded
 * LC of a call known to be clear, its LC not read whole with it; @shift: its
 * EMB says it is another part of a superframe. Another's, or the same
 * talker's encrypted voice? Then it is held from this burst on (what is
 * still held from before is the clear call's), and given if its LC, whole or
 * as good as (not once it looked like the encrypted one), says clear again */
static void watch(int ts, int k, const uint8_t *frag, int shift, int cc)
{
    struct slot *s = &slots[ts];
    int other = 1, priv = 0;

    if (k < 4) {                        /* (burst F has none) */
        dmr_emb_cmp_add(&s->cmp[0], s->clear_lc, k, frag);
        other = dmr_emb_cmp_other(&s->cmp[0]);
        priv = dmr_emb_cmp_priv(&s->cmp[0]);
        if (k == 3)
            s->also_run = other ? s->also_run + 1 : 0;
        for (int i = 0; i < s->also_n; i++) {
            dmr_emb_cmp_add(&s->cmp[1 + i], s->also[i], k, frag);
            if (!dmr_emb_cmp_other(&s->cmp[1 + i]) && s->also_run - (k == 3) < s->also_max)
                other = priv = 0;       /* it is that, and no more of them in a row than it sends */
        }
        if (s->own == OWN_KNOWN && !dmr_emb_cmp_other(&s->own_cmp))
            other = priv = 0;
    } else {
        other = 0;
    }
    if (s->crypt == 0 && (other || priv || shift)) {
        if (playing == ts)
            held.ok = held.n;
        s->crypt = -1;
        s->sus = shift ? 2 : 1;
    } else if (s->sus == 1 && k < 4 && !other && !priv) {
        s->crypt = 0;                   /* some errors only: with the next fragment it is clear_lc's */
        s->sus = s->sus_priv = 0;
    }
    if (s->sus && k == 4)
        s->sus = 2;                     /* from here on: its LC */
    s->sus_priv = s->sus && (s->sus_priv || priv);
    if (s->sus && !s->sus_priv && k == 3 && dmr_emb_cmp_same(&s->cmp[0]))
        call_lc(ts, s->clear_lc, cc);
    if (k == 3 && s->crypt < 0 && s->own >= OWN_2ND && !s->sus_priv && s->own_cmp.n == 4 && s->own_cmp.all <= OWN_WRONG) {
        s->crypt = s->sus = 0;          /* as in the superframe before it, straight after its header: its own */
        s->own = OWN_KNOWN;
    }
}

/* burst @k (as watch()) of a superframe, and what its EMB says of its place (@lcss; -1 no good EMB): kept in the
 * call's first one, then compared with that. 1: the place is as in that one */
static int own_place(struct slot *s, int k, const uint8_t *frag, int lcss)
{
    if (s->own == OWN_1ST) {
        if (k < 4)
            memcpy(s->own_f[k], frag, 4);
        s->own_lcss[k] = (uint8_t)lcss;
        s->own_n += lcss >= 0;
    } else if (s->own) {
        if (k < 4) {
            if (k <= s->own_cmp.last)
                dmr_emb_cmp_reset(&s->own_cmp);
            s->own_cmp.last = (int8_t)k;
            s->own_cmp.n++;
            for (int i = 0; i < 4; i++)
                s->own_cmp.all += (uint8_t)__builtin_popcount(frag[i] ^ s->own_f[k][i]);
        }
        return lcss == s->own_lcss[k];
    }
    return 0;
}

/* a PI header: the voice after it is encrypted, whatever the LC says */
static void call_pi(int ts)
{
    struct slot *s = &slots[ts];

    if (s->active && s->voiced)
        call_end(ts);
    call_start(ts);
    s->crypt = 1;
    if (playing == ts && s->ids)
        show_ids(ts);           /* else with its LC, the embedded one at the latest */
}

/* a voice burst of the call played (timeslot @ts) */
static void voice(int ts, const uint8_t *b)
{
    uint8_t ambe[3][DMR_AMBE_BYTES];

    if (slots[ts].crypt == 1) {
        held_drop();
        return;
    }
    dmr_voice_frames(b, ambe);
    dv_speaker_only = 1;                /* the speaker's: the tap's are the held ones */
    for (int f = 0; f < 3; f++)
        if (dv_voice)
            dv_voice(1, ambe[f], DMR_AMBE_BYTES);
    dv_speaker_only = 0;
    for (int f = 0; f < 3; f++) {
        if (held.n >= HOLD_N)
            held_out(1);                /* full: the oldest goes, out if it may */
        if (held.n >= HOLD_N || (slots[ts].crypt < 0 && !slots[ts].sus && held.n - held.ok >= HOLD_NEW && !held.ok)) {
            held.rd = (held.rd + 1) % HOLD_N;
            held.n--;
        }
        memcpy(held.f[(held.rd + held.n++) % HOLD_N], ambe[f], DMR_AMBE_BYTES);
    }
    if (slots[ts].crypt == 0)
        held.ok = held.n;
    held_out(HOLD_STEP);
}

/* a repeater on the air, its colour code and what each timeslot is used
 * for (dmr.h), before any filter: every burst with a sync */
static void repeater(const dmr_burst_t *b, int ts)
{
    uint8_t cc, dt;

    if (b->sync == DMR_SYNC_NONE)
        return;
    if (!DMR_SYNC_IS_BS(b->sync)) {
        dmr_stats.direct_bursts++;
        return;
    }
    if (DMR_SYNC_IS_VOICE(b->sync)) {
        dmr_stats.rpt_use[ts] = DMR_RPT_USED;
    } else {
        if (!dmr_slot_type(b->bits, &cc, &dt))
            return;                     /* too weak to say */
        dmr_stats.rpt_cc1 = (uint8_t)(cc + 1);
        /* a control block is the repeater's own talk, or a radio's: no call */
        if (dt != DMR_DT_CSBK)
            dmr_stats.rpt_use[ts] = dt == DMR_DT_IDLE || dt == DMR_DT_TERMINATOR_LC ? DMR_RPT_FREE : DMR_RPT_USED;
    }
    dmr_stats.rpt_bursts++;
}

/* the receive words' clock (dmr.h dmr_rx_clock): when the last sample given came */
static uint32_t clk_last;
static int clk_ok, bs_line;

void dmr_rx_clock(uint32_t t_last)
{
    clk_last = t_last;
    clk_ok = 1;
}

/* a repeater's burst for its slot clock (dmr_rptx.h), whatever the filters
 * say; one without a sync too, on a repeater's time line. Its first symbol's
 * centre is at dmd->t in the filtered samples: half a symbol (2.5 samples)
 * and the filter's delay (20) before that it began to come in */
static void slot_clock(const dmr_burst_t *b)
{
    uint8_t at = 0, tc = 0, lcss, cc = 0, dt;
    int tact, known;

    if (b->sync != DMR_SYNC_NONE)
        bs_line = DMR_SYNC_IS_BS(b->sync);
    if (!bs_line || !clk_ok)
        return;
    tact = dmr_tact(b->cach, &at, &tc, &lcss);
    known = DMR_SYNC_IS_DATA(b->sync) ? dmr_slot_type(b->bits, &cc, &dt) : 0;
    dmr_rptx_burst(clk_last - (dmd->x.n - 1 - (uint32_t)(dmd->t >> 12)) - (DMR_RRC_TAPS / 2 + 2), tact, at, tc, known ? cc : -1);
}

static void on_burst(void *ctx, const dmr_burst_t *b)
{
    uint32_t n = burst_n++;
    struct slot *s;
    int ts, ts_ok;

    (void)ctx;
    /* the timeslot: from a repeater's CACH, a direct mode sync, or (a
     * mobile's sync) timeslot 1 */
    if (DMR_SYNC_IS_BS(b->sync)) {
        uint8_t at, tc, lcss;

        if (dmr_tact(b->cach, &at, &tc, &lcss))
            phase = (int)((tc - n) & 1);
    } else if (b->sync == DMR_SYNC_TS1_VOICE || b->sync == DMR_SYNC_TS1_DATA
               || b->sync == DMR_SYNC_MS_VOICE || b->sync == DMR_SYNC_MS_DATA) {
        phase = (int)((0 - n) & 1);
    } else if (b->sync == DMR_SYNC_TS2_VOICE || b->sync == DMR_SYNC_TS2_DATA) {
        phase = (int)((1 - n) & 1);
    }
    ts = (int)((n + (uint32_t)phase) & 1);
    s = &slots[ts];
    ts_ok = dvf_dmr_ts_ok(&dv_filter, ts);
    slot_clock(b);
    repeater(b, ts);

    if (DMR_SYNC_IS_DATA(b->sync)) {
        uint8_t cc, dt, lc[12];

        s->pos = -1;
        if (!dmr_slot_type(b->bits, &cc, &dt)) {
            /* too weak to say what it is; if what it holds is a PI header's, it is one */
            if (ts_ok && s->active && dmr_bptc196(b->bits, lc) && dmr_crc_ccitt_check(lc, DMR_PI_MASK))
                call_pi(ts);
            return;
        }
        dvf_heard_code(DVF_DMR, cc);
        dvf_heard_ts(ts + 1);
        if (!ts_ok || !dvf_dmr_cc_ok(&dv_filter, cc)) {
            if (dt == DMR_DT_VOICE_LC_HEADER)
                dvf_heard_pass(DVF_DMR, 0);
            return;             /* the other timeslot or system: not followed */
        }
        if (dt == DMR_DT_VOICE_LC_HEADER && dmr_bptc196(b->bits, lc)
            && dmr_full_lc_check(lc, DMR_MASK_VOICE_LC_HEADER)) {
            dmr_stats.headers++;
            if (s->active && s->voiced)
                call_end(ts);   /* another call: the last one's end was lost */
            s->chain = !s->active || (s->chain && n - s->hdr_n == 2);
            s->hdr_n = n;
            call_start(ts);
            call_lc(ts, lc, cc);
        } else if (dt == DMR_DT_TERMINATOR_LC && dmr_bptc196(b->bits, lc)
                   && dmr_full_lc_check(lc, DMR_MASK_TERMINATOR_LC) && s->active) {
            if (dmr_lc_privacy(lc) > 0)
                call_lc(ts, lc, cc);    /* shown as that; what is still held is not played */
            else if (s->sus && !s->sus_priv && !memcmp(lc, s->clear_lc, sizeof s->clear_lc))
                s->crypt = 0;           /* it was the known clear call's voice all the time */
            call_end(ts);
        } else if (dt == DMR_DT_PI_HEADER && dmr_bptc196(b->bits, lc) && !dmr_crc_ccitt_check(lc, DMR_PI_MASK)
                   && (dmr_full_lc_check(lc, DMR_MASK_VOICE_LC_HEADER) || dmr_full_lc_check(lc, DMR_MASK_TERMINATOR_LC))) {
            /* a voice LC header or a terminator, its slot type misread (1 in
             * 5000 of a weak call's): no verdict to the call's end, its LC
             * has to say again what it is. Any other burst that says it is a
             * PI header is one, whatever is left of what it holds */
            doubt(ts);
        } else if (dt == DMR_DT_PI_HEADER) {
            call_pi(ts);
        } else if (dt == DMR_DT_CSBK && dmr_bptc196(b->bits, lc)) {
            uint32_t src, dst;

            /* "is this station there?", before a private call: for the call
             * alert alone. It asks for an answer; none is sent */
            if (dmr_csbk_uu_v_req(lc, &dst, &src))
                dv_call_page(DV_MODE_DMR, 0, src, dst);
        }
        return;
    }

    /* a voice burst: A (its sync), or the next of the superframe followed */
    if (DMR_SYNC_IS_VOICE(b->sync)) {
        if (!ts_ok)
            return;             /* the timeslot not listened to */
        if (s->pos < 0)
            s->cc = -1;
        if (s->voiced && (s->pos != 5 || s->odd))
            doubt(ts);          /* not where the superframe goes on */
        s->pos = 0;
        s->bad_emb = 0;
        if (dv_filter.dmr_cc < 0)
            call_start(ts);     /* late entry: no LC needed to play */
    } else if (s->pos >= 0) {
        s->pos = (s->pos + 1) % 6;
    } else {
        return;
    }
    if (s->pos > 0) {
        uint8_t cc, pi, lcss, frag[4], lc[9];
        int whole = s->emb.n == 3;      /* this one would be the 4th fragment */
        int emb = dmr_emb(b->bits, &cc, &pi, &lcss) && (s->cc < 0 || cc == s->cc);
        int lc_in = 0, shift = 0, own;

        dmr_embedded(b->bits, frag);

        if (emb) {
            dvf_heard_code(DVF_DMR, cc);
            dvf_heard_ts(ts + 1);
            if (!dvf_dmr_cc_ok(&dv_filter, cc))
                dvf_heard_pass(DVF_DMR, 0);     /* another system's: as a bad EMB */
        }
        /* a good EMB of the voice's colour code (a random word passes the
         * QR (16,7,6) one time in 4), the one listened to */
        if (emb && dvf_dmr_cc_ok(&dv_filter, cc)) {
            s->bad_emb = 0;
            s->cc = cc;
            shift = lcss != (s->pos == 1 ? DMR_LCSS_FIRST : s->pos == 4 ? DMR_LCSS_LAST : s->pos == 5 ? DMR_LCSS_SINGLE :
                             DMR_LCSS_CONT);
            if (dv_filter.dmr_cc >= 0)
                call_start(ts); /* late entry, a colour code set: from its first EMB */
            if (dmr_emb_lc_add(&s->emb, lcss, frag, lc)) {
                lc_in = dmr_lc_privacy(lc) >= 0;
                call_start(ts);
                call_lc(ts, lc, cc);
            } else if (whole && lcss == DMR_LCSS_LAST && s->active && s->crypt < 0 && s->known
                       && dmr_emb_lc_like(&s->emb, s->clear_lc)) {
                call_lc(ts, s->clear_lc, cc);
            }
        } else {
            dmr_stats.bad_emb++;
            if (++s->bad_emb >= 2) {
                s->pos = -1;    /* the voice is over, or too weak */
                return;
            }
        }
        own = own_place(s, s->pos - 1, frag, emb ? lcss : -1);
        if (s->own == OWN_KNOWN)
            shift = emb && !own;
        else if (!own && s->own == OWN_2ND)
            s->own = OWN_NO;
        if (lc_in)
            cmp_reset(s);       /* it has said it */
        else if (s->active && (s->crypt == 0 || s->sus))
            watch(ts, s->pos - 1, frag, shift, s->cc);
    } else if (b->sync == DMR_SYNC_NONE && (s->bad_emb || b->mse > A_MSE_MAX)) {
        s->pos = -1;            /* an A without its sync: not voice */
        return;
    }
    if (s->pos == 0) {
        if (s->chain && !s->voiced && n - s->hdr_n == 2)
            s->own = OWN_1ST;
        else if (s->own == OWN_1ST && s->own_n == 5)
            s->own = OWN_2ND;
        else if (s->own != OWN_KNOWN)
            s->own = OWN_NO;
        s->own_n = 0;
        dmr_emb_cmp_reset(&s->own_cmp);
    }
    dmr_stats.voice++;
    dmr_stats.last_mse = b->mse;
    s->odd = s->bad_emb && b->mse > A_MSE_MAX;
    if (s->active) {
        s->last = now;
        s->voiced = 1;
        if (playing == ts)
            voice(ts, b->bits);
    }
}

static void dmr_rx_start(void)
{
    dmr_demod_init(dmd, on_burst, NULL);
    memset(slots, 0, sizeof slots);
    for (int ts = 0; ts < 2; ts++) {
        slots[ts].pos = -1;
        slots[ts].cc = -1;
        slots[ts].crypt = -1;
        dmr_emb_lc_reset(&slots[ts].emb);
    }
    if (playing >= 0)
        dv_call_end();
    playing = -1;
    closing = 0;
    held_drop();
    phase = 0;
    burst_n = 0;
    bs_line = 0;
    now = 0;
}

static void dmr_rx_samples(const int16_t *x, int n)
{
    dmr_demod_samples(dmd, x, n);
    now += (uint32_t)n;
    dmr_stats.syncs = dmd->syncs;
    dmr_stats.bursts = dmd->bursts;
    dmr_stats.lost = dmd->lost;
    for (int ts = 0; ts < 2; ts++) {
        uint32_t t = slots[ts].pos < 0 ? LOST_TIMEOUT : CALL_TIMEOUT;

        if (slots[ts].active && now - slots[ts].last >= t)
            call_end(ts);
    }
    for (; closing && now - close_t >= HOLD_EACH; close_t += HOLD_EACH) {
        held_out(1);
        if (!held.ok)
            play_end(0);
    }
    dv_call_tick(now / (RATE / 1000));
}

/* ---- transmitting ---- */

static uint32_t tx_src;          /* our ID (SET > My Station), at each start */
#define TX_SRC  tx_src
/* the call's destination and colour code, at each start: SET > DV
   Modes' TX settings once DMR's bench lock is off, else 91 and 1, as
   always (dv_tx.h) */
static uint32_t tx_dst;
static uint8_t tx_cc, tx_flco;
#define TX_DST tx_dst
#define TX_CC  tx_cc
#define VOICE_HEADERS 3
#define PERIOD 288              /* symbols: two slots, 60 ms */
#define GUARD  12               /* before the burst: the CACH's place */
#define QN 12                   /* AMBE frames queued at most */

static struct txmod mod;
static uint8_t burst[DMR_BURST_BYTES];  /* the burst being sent */
static int sym_i;               /* its period's next symbol, 0 .. PERIOD - 1 */
static int seq;                 /* bursts made: headers, then voice A .. F */
static int ending, done;        /* tx_stop() asked; the terminator sent */
static int term;                /* the burst is the terminator */
static uint8_t lc[9], frags[4][4], silence[9];
static ambe_encoder *const enc = &dv_area.dmr.enc;
static int16_t pcm[AMBE_N];
static int nin;
static uint8_t queue[QN][9];
static int q_rd, q_n;

/* -- through a repeater (dmr_rptx.h): one wake-up burst, or our timeslot
 * alone, the carrier off outside our bursts. The samples run on a clock:
 * dmr_tx_clock says when the next one goes into the transmit words, and
 * nothing is sent before that is known, or after it jumped. */
#define SPS     (RATE / 4800)
#define TX_LEAD 78              /* the first symbol asked for to the burst's start: 12 of guard, the pulse's
                                   centre 4 symbols on, less half a symbol: 77.5 samples */
#define GATE_AT 8               /* the DSP's filter for the frequency lags its gate by this */
#define GATE_ON  (TX_LEAD - 24 + GATE_AT)       /* its 1 ms ramp before the burst ... */
#define GATE_OFF (TX_LEAD + 132 * SPS + GATE_AT)        /* ... and after it */
#define CLK_OFF_MAX 6           /* 0.25 ms: the words were placed anew, or the clock jumped */
static int rk;                  /* DMR_RPTX_* of this key-up */
static int synced;
static uint32_t wait_n;         /* samples to the start */
static uint32_t run_n;          /* samples since */
static uint32_t next_t;         /* the next sample's time */
uint8_t dmr_tx_on[LINK_TX_PER];

void dmr_tx_clock(uint32_t t)
{
    int32_t off = (int32_t)(t - next_t);

    if (!rk || done)
        return;
    if (synced) {
        if (off > CLK_OFF_MAX || off < -CLK_OFF_MAX)
            done = 1;                   /* not one burst more: it could be in the other slot */
        return;
    }
    next_t = t;
    if (rk == DMR_RPTX_WAKE) {
        wait_n = 240;                   /* anywhere: nobody else is on the channel */
    } else {
        uint32_t at;

        if (ending || !dmr_rptx_slot(t + TX_LEAD + 48, &at)) {
            done = 1;
            return;
        }
        wait_n = at - TX_LEAD - t;
    }
    synced = 1;
}

static void queue_next(uint8_t *out)
{
    if (!q_n) {
        memcpy(out, silence, 9);
        if (!ending)                    /* the end's silence is no underrun */
            dmr_stats.underruns++;
        return;
    }
    memcpy(out, queue[q_rd], 9);
    q_rd = (q_rd + 1) % QN;
    q_n--;
}

/* the next burst: a voice LC header, voice A .. F, or the terminator */
static void make_burst(void)
{
    if (term) {                         /* the terminator was sent */
        done = 1;
        return;
    }
    if (ending && seq >= VOICE_HEADERS && (seq - VOICE_HEADERS) % 6 == 0 && !q_n) {
        uint8_t full[12];               /* a superframe over, nothing queued: the end */

        dmr_full_lc_make(lc, DMR_MASK_TERMINATOR_LC, full);
        dmr_burst_data(burst, full, TX_CC, DMR_DT_TERMINATOR_LC, DMR_SYNC_MS_DATA);
        term = 1;
        return;
    }
    if (rk == DMR_RPTX_WAKE) {          /* the one burst: "repeater, start" */
        uint8_t csbk[12];

        dmr_rpt_wake_make(csbk, DMR_RPT_BS_ADDRESS, TX_SRC);
        dmr_burst_data(burst, csbk, TX_CC, DMR_DT_CSBK, DMR_SYNC_MS_DATA);
        term = 1;
        return;
    }
    if (seq < VOICE_HEADERS) {
        uint8_t full[12];

        dmr_full_lc_make(lc, DMR_MASK_VOICE_LC_HEADER, full);
        dmr_burst_data(burst, full, TX_CC, DMR_DT_VOICE_LC_HEADER, DMR_SYNC_MS_DATA);
    } else {
        uint8_t ambe[3][DMR_AMBE_BYTES];
        int v = (seq - VOICE_HEADERS) % 6;

        for (int f = 0; f < 3; f++)
            queue_next(ambe[f]);
        if (v == 0) {
            dmr_burst_voice_sync(burst, ambe, DMR_SYNC_MS_VOICE);
        } else if (v < 5) {
            static const uint8_t lcss[4] = { DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST };

            dmr_burst_voice_emb(burst, ambe, TX_CC, 0, lcss[v - 1], frags[v - 1]);
        } else {
            static const uint8_t null_frag[4];

            dmr_burst_voice_emb(burst, ambe, TX_CC, 0, DMR_LCSS_SINGLE, null_frag);
        }
        dmr_stats.tx_bursts++;
    }
    seq++;
}

/* the next symbol for txmod: dibit 01 +3, 00 +1, 10 -1, 11 -3; 0 outside
 * the burst */
static float next_symbol(void)
{
    static const float level[4] = { 1.0f, 3.0f, -1.0f, -3.0f };
    int i = sym_i, k = i - GUARD;

    if (done)
        return 0.0f;
    if (++sym_i == PERIOD) {
        sym_i = 0;
        make_burst();
    }
    if (k < 0 || k >= 132)
        return 0.0f;
    return level[(burst[k >> 2] >> (6 - 2 * (k & 3))) & 3];
}

static void dmr_tx_start(void)
{
    struct settings s;

    struct dv_tx_cfg t;

    settings_get(&s);
    tx_src = s.dmr_id;
    dv_tx_effective(DVTX_DMR, &s, &t);
    tx_cc = t.dmr_cc;
    if (t.dmr_contact) {                /* a private call (FLCO unit to unit) */
        tx_dst = t.dmr_contact;
        tx_flco = DMR_FLCO_UNIT;
    } else {                            /* the group call, as always */
        tx_dst = t.dmr_tg;
        tx_flco = DMR_FLCO_GROUP;
    }
    if (dv_feed) {                      /* the hotspot (dv_feed.h): the network's caller and talk group */
        if (dv_feed->src_id)
            tx_src = dv_feed->src_id;
        if (dv_feed->dst_id) {
            tx_dst = dv_feed->dst_id;
            tx_flco = dv_feed->priv == 1 ? DMR_FLCO_UNIT : DMR_FLCO_GROUP;
        }
        if (dv_feed->cc <= 15)
            tx_cc = dv_feed->cc;
    }
    int16_t zero[AMBE_N];

    txmod_rrc(&mod, RATE, 4800, 0.2f, 648.0f);
    dmr_lc_make(lc, tx_flco, 0, TX_DST, TX_SRC);
    dmr_emb_lc_make(lc, frags);
    ambe_enc_init(enc);
    memset(zero, 0, sizeof zero);
    for (int i = 0; i <= AMBE_ENC_DELAY; i++)   /* a silent frame, for underruns */
        ambe_enc_frame(enc, zero, silence);
    ambe_enc_init(enc);
    nin = 0;
    q_rd = q_n = 0;
    seq = 0;
    sym_i = 0;
    ending = done = term = 0;
    rk = dv_feed ? DMR_RPTX_DIRECT : dmr_rptx_kind();
    synced = 0;
    wait_n = run_n = 0;
    make_burst();
    dmr_stats.tx_starts++;
}

static void dmr_tx_stop(void)
{
    ending = 1;
}

/* a sample of the audio into the encoder; its frames into the queue */
static void encode(int16_t mic)
{
    if (dv_feed) {                      /* the hotspot's frames, not the encoder's (dv_feed.h) */
        uint8_t f[9];

        if (dv_feed_step(&nin, 1, f) && q_n < QN) {
            memcpy(queue[(q_rd + q_n) % QN], f, 9);
            q_n++;
        }
        return;
    }
    pcm[nin++] = mic;
    if (nin == AMBE_N) {
        uint8_t f[9];

        nin = 0;
        if (ambe_enc_frame(enc, pcm, f) && q_n < QN) {
            memcpy(queue[(q_rd + q_n) % QN], f, 9);
            q_n++;
        }
    }
}

/* the same through a repeater */
static int rpt_sample(int16_t mic, int16_t out[LINK_TX_PER])
{
    if (!ending && run_n && rk == DMR_RPTX_VOICE)
        encode(mic);
    if (ending && !run_n)
        done = 1;                       /* let go before the first burst */
    for (int i = 0; i < LINK_TX_PER; i++, next_t++) {
        uint32_t p;
        float hz;

        out[i] = 0;
        dmr_tx_on[i] = 0;
        if (done || !synced)
            continue;
        if (wait_n) {
            wait_n--;
            continue;
        }
        p = run_n++ % (PERIOD * SPS);
        hz = txmod_sample(&mod, next_symbol) * (32767.0f / LINK_DEV_FULL);
        out[i] = (int16_t)(hz > 32767.0f ? 32767 : hz < -32767.0f ? -32767 : (int)hz);
        dmr_tx_on[i] = p >= GATE_ON && p < GATE_OFF;
        if (term && p == GATE_OFF + 30)
            done = 1;                   /* the wake-up or the terminator is out, its ramp too */
    }
    return !done;
}

static int dmr_tx_sample(int16_t mic, int16_t out[LINK_TX_PER])
{
    int a = mic < 0 ? -mic : mic;

    if (a > dmr_stats.tx_peak)
        dmr_stats.tx_peak = a;
    if (rk)
        return rpt_sample(mic, out);
    if (!ending)                        /* the audio after the end: not sent */
        encode(mic);
    for (int i = 0; i < LINK_TX_PER; i++) {
        float hz = txmod_sample(&mod, next_symbol);
        int d = (int)(hz * (32767.0f / LINK_DEV_FULL));

        out[i] = (int16_t)(d > 32767 ? 32767 : d < -32767 ? -32767 : d);
    }
    return !done;
}

const struct dv_mode dv_dmr = {
    "DMR", dmr_rx_start, dmr_rx_samples, dmr_tx_start, dmr_tx_sample, dmr_tx_stop, 0, 0     /* tx_per, tx_step: LINK_TX_PER, LINK_STEP */
};
