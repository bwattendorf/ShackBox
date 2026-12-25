/* The code plug channel ShackBox is on, in a card app (app/cp_kit.c),
 * through the launch block's bytes (lib/launch.c, lib/launch_cp.c), with
 * the real tx_guard.c, duplex.c, txfreq.c, tone_sql.c and tx_enable.c: a
 * key-up there as the channel says or refused, a receive-only one never;
 * the app off it: the operator's own settings; a block that does not come,
 * or is not whole: Transmit OFF */
#include "host.h"
#include "lib.h"
#include "../app/cp_kit.h"
#include "../app/tx_enable.h"
#include "../drivers/duplex.h"
#include "../drivers/radio.h"
#include "../drivers/tone_sql.h"
#include "../drivers/tx_guard.h"
#include "../drivers/txfreq.h"
#include "../rtos/settings.h"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

struct radio_state radio;
struct tone_cfg radio_tone;
void (*volatile radio_cp_leave)(void);
volatile int radio_want_filter = -1, radio_filter_before = -1;
static struct settings saved;
static int kept_fm = -1;
static uint8_t split_saved;

void settings_get(struct settings *s) { *s = saved; }
int radio_filter_ok(int mode, int f) { (void)mode; return f >= 0 && f < 2; }
void radio_filter(int f) { radio.filter = f; }
void radio_mode_keep(int mode, int f, int agc)
{
    (void)agc;
    if (mode == RADIO_FM)
        kept_fm = f;
}

/* radio.c: at @hz, @mode, then what radio_poll does off a channel */
static void go(uint32_t hz, int mode)
{
    if (radio_want_filter >= 0) {               /* radio_request */
        radio_filter_before = radio_want_filter;
        radio_want_filter = -1;
    }
    if (mode < 0)
        mode = tx_guard_cp_back_mode(hz, radio.mode);
    radio.hz = hz;
    radio.mode = mode;
    if (mode == RADIO_FM && kept_fm >= 0)
        radio.filter = kept_fm;
    tx_guard_set_dial(hz);
}

static void poll(void)
{
    if (tx_guard_cp_away()) {
        radio_cp_leave();
        tx_guard_cp_left();
    }
}

static int key(void)
{
    struct duplex_tx t;
    uint32_t dial, hz;

    if (txfreq_plan(TXG_SRC_MIC, radio.mode, radio.hz, radio.hz, 0, &hz) != TXF_OK)
        return TXG_TX_FREQ;
    dial = hz;
    if (!txfreq_split())
        duplex_plan(TXG_SRC_MIC, radio.mode, radio.hz, dial, &t), hz = t.tx_hz;
    tx_guard_cp_sends(radio.mode == RADIO_FM ? tone_tx_id(&radio_tone, radio.filter != 0, 0) : 0);
    return tx_guard_may_key(TXG_SRC_MIC, hz, radio.mode, 0);
}

static uint32_t sends_at;
static uint32_t tx_at(void)
{
    struct duplex_tx t;

    duplex_plan(TXG_SRC_MIC, radio.mode, radio.hz, radio.hz, &t);
    sends_at = t.tx_hz;
    return sends_at;
}

/* an app's start with @c in the block, as app_kit.c: its card_ready, then
 * its radio's first tuning (@tuned: START said where) */
static void start(const struct launch_cp *c, int carried, int tuned, uint32_t hz, int mode)
{
    static uint8_t block[LAUNCH_SIZE];
    struct launch_in in, got;

    launch_in_init(&in);
    if (c) {
        in.has_cp = 1;
        in.cp = *c;
    }
    CHECK_EQ(launch_in_put(LAUNCH_IN(block), 77, &in), 0);
    CHECK_EQ(launch_in_get(LAUNCH_IN(block), 77, &got), LAUNCH_OK);
    CHECK_EQ(got.has_cp, c != 0);

    tx_guard_init();
    tx_guard_cp_put(&(struct tx_guard_cp_ch){ 0 });
    radio = (struct radio_state){ .rx = 1 };
    radio_cp_leave = 0;
    kept_fm = -1;
    memset(&saved, 0, sizeof saved);            /* the file: the operator's own VFO */
    saved.hz = MHZ(146.52);
    saved.mode = RADIO_USB + 1;
    saved.tone_mode = TONE_SAVED_TONE;
    saved.tone_ctcss = 9;
    saved.dup_dir = DUP_SAVED_PLUS;
    saved.dtx_on = TXF_SAVED_ON;
    saved.split_on = split_saved;
    saved.split_hz = split_saved ? MHZ(146.40) : 0;
    saved.vs_filter[RADIO_FM] = 1;
    cp_kit_load(&got);
    tx_enable_load_carried(&saved, carried);
    duplex_load(&saved);
    txfreq_load(&saved);
    tone_cfg_load(&radio_tone, saved.tone_mode, saved.tone_ctcss, saved.tone_dcs, saved.tone_dcs_inv);
    cp_kit_start(&got, tuned, &hz, &mode);
    go(hz, mode);
    poll();
}

static struct launch_cp fm(uint32_t hz, uint32_t tx)
{
    struct tone_cfg t = { .mode = TONE_TONE, .ctcss = 12 };
    struct launch_cp c = { .hz = hz, .tx_hz = tx, .mode = RADIO_FM, .rx_only = !tx, .back = RADIO_USB + 1, .narrow = 1 };

    tone_cfg_store(&t, &c.tone_mode, &c.tone_ctcss, &c.tone_dcs, &c.tone_dcs_inv);
    c.id = tone_tx_id(&t, 1, 0);
    return c;
}

static void own_vfo(void)               /* off it: all of his */
{
    CHECK(tx_guard_cp_vfo());
    CHECK_EQ(radio_tone.mode, TONE_TONE);
    CHECK_EQ(radio_tone.ctcss, 8);
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(txfreq_dtx(), 1);
    CHECK_EQ(txfreq_split(), 0);
}

int main(void)
{
    const int on = TX_CARRY_ON | TX_CARRY_CP;
    struct launch_cp c = fm(MHZ(146.80), MHZ(145.80));

    /* on it: its tone, width and shift; a key-up as it says */
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(tx_guard_enabled(), 1);
    CHECK_EQ(radio.hz, MHZ(146.80));
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK_EQ(radio.filter, 1);
    CHECK_EQ(radio_tone.ctcss, 12);
    CHECK_EQ(txfreq_dtx(), 0);
    CHECK_EQ(tx_at(), MHZ(145.80));
    CHECK_EQ(key(), TXG_OK);
    radio_tone.ctcss = 3;                       /* not what it says */
    CHECK_EQ(key(), TXG_CP_NOT);
    radio_tone.ctcss = 12;
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.80), RADIO_FM, 0), TXG_CP_NOT);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_ASKED, MHZ(146.20), RADIO_FM, 0), TXG_CP_NOT);
    /* the app tunes: refused until his settings are back, then his VFO */
    radio_want_filter = 1;                      /* a width asked on it, not taken yet: not his */
    go(MHZ(147.42), -1);
    CHECK_EQ(radio.mode, RADIO_USB);
    CHECK_EQ(key(), TXG_CP_WAIT);
    poll();
    CHECK_EQ(radio_want_filter, -1);
    CHECK_EQ(radio_filter_before, -1);
    own_vfo();
    CHECK_EQ(kept_fm, 0);
    txfreq_set_dtx(0);
    duplex_clear();
    CHECK_EQ(key(), TXG_OK);
    go(MHZ(146.80), RADIO_FM);                  /* and back there: the VFO in this run */
    poll();
    CHECK(tx_guard_cp_vfo());
    start(&c, on, 0, MHZ(146.52), RADIO_USB);   /* a width asked with the leaving: that frequency's */
    go(MHZ(147.42), RADIO_FM);
    radio_want_filter = 1;
    poll();
    CHECK_EQ(radio_want_filter, 1);
    radio_want_filter = -1;

    /* SIMPLEX by hand in ShackBox: talk around here too */
    c.around = 1;
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(tx_at(), MHZ(146.80));
    CHECK_EQ(key(), TXG_OK);
    c.around = 0;

    /* his SPLIT ON: off on the channel, back off it */
    split_saved = TXF_SAVED_ON;
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(key(), TXG_OK);
    go(MHZ(147.42), -1);
    poll();
    CHECK_EQ(txfreq_split(), 1);
    split_saved = 0;

    /* receive only: never, from any source, any way it is set */
    c = fm(MHZ(146.58), 0);
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(tx_guard_enabled(), 1);
    for (int src = 0; src < TXG_SRC_N; src++)
        for (int m = 0; m < RADIO_MODES; m++) {
            int why = tx_guard_may_key(src, MHZ(146.58), m, 0);

            CHECK(why != TXG_OK);
        }
    CHECK_EQ(key(), TXG_CP_RX_ONLY);
    /* the same for a part of it the radio cannot send: it has a TX frequency */
    c = fm(MHZ(146.58), MHZ(146.58));
    c.rx_only = 1;
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(key(), TXG_CP_RX_ONLY);
    for (int m = 0; m < RADIO_MODES; m++)
        CHECK(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.58), m, 0) != TXG_OK);
    c = fm(MHZ(146.58), 0);
    /* START with another frequency: off it from the first, his settings */
    start(&c, on, 1, MHZ(147.42), RADIO_FM);
    CHECK_EQ(radio.hz, MHZ(147.42));
    own_vfo();
    CHECK_EQ(radio.filter, 0);
    /* START with the channel's own frequency: on it */
    start(&c, on, 1, MHZ(146.58), RADIO_FM);
    CHECK_EQ(key(), TXG_CP_RX_ONLY);
    CHECK_EQ(radio_tone.ctcss, 12);

    /* a DV channel: no codes of it here, so nothing sent there */
    c = (struct launch_cp){ .hz = MHZ(441.0), .tx_hz = MHZ(441.0), .id = 0x80001234u, .mode = RADIO_DMR, .back = RADIO_FM + 1 };
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(radio.mode, RADIO_DMR);
    CHECK_EQ(key(), TXG_CP_NOT);
    /* nor once changed by hand: what a DV key-up here would send is not known
       (radio.c: 0), so it is not the channel's, whatever mode it was */
    for (int m = 0; m < RADIO_MODES; m++) {
        uint32_t id = m == RADIO_FM ? tone_tx_id(&radio_tone, radio.filter != 0, 0) : 0;

        go(MHZ(441.0), m);
        tx_guard_cp_hand(radio.mode, id, -1);
        CHECK_EQ(key() == TXG_CP_NOT, RADIO_MODE_DV(m));        /* some of the others are refused for reasons of their own */
        CHECK(m != RADIO_FM || key() == TXG_OK);
    }
    c = fm(MHZ(146.55), MHZ(146.55));
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(key(), TXG_OK);
    go(MHZ(146.55), RADIO_DV);
    tx_guard_cp_hand(radio.mode, 0, -1);
    CHECK_EQ(key(), TXG_CP_NOT);
    /* its transmit rule: with what the receiver there knows */
    c = fm(MHZ(146.55), MHZ(146.55));
    c.rule = TXG_CP_FREE;
    start(&c, on, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(key(), TXG_CP_TELL);
    tx_guard_set_air(TXG_AIR_BUSY, TXG_AIR_FREE);
    CHECK_EQ(key(), TXG_BUSY);
    tx_guard_set_air(TXG_AIR_FREE, TXG_AIR_BUSY);
    CHECK_EQ(key(), TXG_OK);

    /* the channel not in the block, or no channel: Transmit OFF, however
       ON it was; on the VFO in ShackBox: as ever */
    start(0, on, 0, MHZ(146.58), RADIO_FM);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key(), TXG_TX_OFF);
    CHECK(tx_guard_cp_vfo());
    start(0, TX_CARRY_ON, 0, MHZ(146.52), RADIO_FM);
    CHECK_EQ(tx_guard_enabled(), 1);
    own_vfo();
    for (int k = 0; k < 3; k++) {
        c = fm(MHZ(146.58), 0);
        if (k == 0)
            c.hz = 0;
        if (k == 1)
            c.mode = RADIO_MODES;
        if (k == 2)
            c.back = RADIO_MODES + 1;
        start(&c, on, 0, MHZ(146.58), RADIO_FM);
        CHECK_EQ(tx_guard_enabled(), 0);
        CHECK_EQ(key(), TXG_TX_OFF);
    }
    /* Transmit OFF in ShackBox: OFF */
    c = fm(MHZ(146.55), MHZ(146.55));
    start(&c, TX_CARRY_CP, 0, MHZ(146.52), RADIO_USB);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key(), TXG_TX_OFF);
    return check_done("cp_kit");
}
