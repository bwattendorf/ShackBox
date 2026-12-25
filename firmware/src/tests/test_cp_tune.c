/* A code plug channel picked (app/cp_tune.c): the golden own.bin's
 * channels (made-up data) through the library's PC build, each set
 * through the radio's own setters (duplex.c, txfreq.c, tone_sql.c,
 * dv_tx.c, dv_filter.c, dv_cs.c: the real ones), and tx_guard.c (the real
 * one) deciding every key-up after the pick, from where the radio IS
 * (radio.hz, as radio.c radio_tx_freq works it out), the radio task's
 * request handling played by radio_turn() as radio_poll does it:
 *   - Transmit stays OFF at power-on, whatever is picked;
 *   - a receive-only channel (TX off, or a part the radio cannot send) is
 *     refused at every key-up there, as wide as its mode, whatever tunes
 *     the radio there and whatever is picked after it, a restart and an
 *     app too, until UNLOCK; a full list never lets one go;
 *   - on any other channel a key-up goes out on the channel's TX
 *     frequency, with its DV codes, or not at all, whatever the source;
 *   - a request refused or overtaken: every key-up refused until what the
 *     pick had set is put back;
 *   - every key-up is refused while a pick is under way;
 *   - no pick while a transmission is under way or asked;
 *   - a channel whose TX is outside the band plan is refused there
 *     (TXG_OUT_OF_BAND): the code plug never widens a band edge;
 *   - the operator's offsets, SPLIT frequency and Auto Repeater never
 *     change from a pick;
 *   - the power cap is not touched; everything saved through
 *     settings_update, the locks and channels in CPLOCKS.BIN
 *     (app/cp_state.c, the real one) at once. */
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "lib.h"
#include "FreeRTOS.h"
#include "radio.h"
#include "settings.h"
#include "tx_guard.h"
#include "duplex.h"
#include "txfreq.h"
#include "tone_sql.h"
#include "dv_tx.h"
#include "dv_filter.h"
#include "dv_cs.h"
#include "shackbox_codeplug.h"
#include "cp_state.h"
#include "dr.h"
#include "errors.h"
#include "fat.h"
#include "remote.h"
#include "sd_paths.h"
#include "../app/cp_tune.c"

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* ---- the radio around it */
struct radio_state radio;
struct radio_tx_state radio_tx;
struct tone_cfg radio_tone;
volatile uint32_t radio_want_hz;
volatile int radio_want_mode = -1, radio_want_filter = -1;
volatile unsigned radio_want_seq;
volatile int radio_want_tx, radio_tx_hold;
static int requests, can_tune = 1, can_set = 1, fm_filters = 3;
static struct settings saved;
static int held, updates, sets;
/* the card: CPLOCKS.BIN alone (app/cp_state.c, the real one, writes it) */
static uint8_t card[32768];
static uint32_t card_n;
static int card_err, card_writes;
uint32_t ic705_dir = 2;
static uint32_t ms = 100000;            /* UNLOCK's clock */
static const struct gen_tx_mode *gen_now;
static const char gen_dummy;

void radio_request(uint32_t hz, int mode)
{
    requests++;
    radio_want_hz = hz;
    radio_want_mode = mode;
    radio_want_seq++;
}

int radio_can_tune(uint32_t hz)
{
    return can_tune && hz >= 30000 && hz <= 470000000;
}

int radio_mode_ok(int mode, uint32_t hz)
{
    return mode >= 0 && mode < RADIO_MODES && hz;
}

int radio_filter_count(int mode)
{
    return mode == RADIO_FM ? fm_filters : 0;
}

const struct gen_tx_mode *gen_tx_now(void)
{
    return gen_now;
}

void settings_get(struct settings *s)
{
    *s = saved;
}

void settings_read(size_t off, void *dst, size_t n)
{
    memcpy(dst, (const char *)&saved + off, n);
}

void settings_set(const struct settings *s)
{
    sets++;
    saved = *s;
}

void settings_update(int (*fn)(struct settings *s, void *arg), void *arg)
{
    if (!held && fn(&saved, arg))
        updates++;
}

int settings_unread(void)
{
    return 0;
}

void settings_cp_mark(int on)
{
    saved.cp_mark = on ? CP_MARK_SAVED : 0;
}

void settings_cp_seq(uint32_t seq, int soon)
{
    (void)soon;
    saved.cp_seq = seq;
}

int fat_find_in(uint32_t dir, const char *name, int want_dir, uint32_t *cluster, uint32_t *size)
{
    CHECK_EQ(dir, 2);
    CHECK_STR(name, SDP_CP_STATE);
    *cluster = 9;
    *size = card_n;
    return card_n ? 0 : E_NOFILE;
}

int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    CHECK(size <= room);
    memcpy(dest, card, size);
    return 0;
}

int fat_write(uint32_t dir, const char *name, const uint8_t *data, uint32_t size, uint16_t date, uint16_t time)
{
    CHECK_EQ(dir, 2);
    CHECK_STR(name, SDP_CP_STATE);
    CHECK(size <= sizeof card);
    if (card_err)
        return card_err;
    memcpy(card, data, card_n = size);
    card_writes++;
    return 0;
}

int fat_done(int r)
{
    return r;
}

/* what the card holds */
static struct tx_guard_cp_saved on_card(void)
{
    struct tx_guard_cp_saved v;

    memset(&v, 0, sizeof v);
    if (card_n) {
        CHECK_EQ(card_n, 20 + sizeof v);
        memcpy(&v, card + 20, sizeof v);
    }
    return v;
}

/* radio.c set_at: the radio there */
static void set_at(uint32_t hz, int mode)
{
    radio.hz = hz;
    radio.mode = mode;
    tx_guard_set_dial(hz);
}

/* radio.c radio_poll's request handling, a turn of the radio task */
static void radio_turn(void)
{
    static unsigned done;

    if (radio_want_seq != done) {
        uint32_t hz;
        int mode;

        done = radio_want_seq;
        hz = radio_want_hz;
        mode = radio_want_mode >= 0 ? radio_want_mode : radio.mode;
        if (hz != radio.hz || mode != radio.mode) {
            if (can_set)
                set_at(hz, mode);
            else {
                radio_want_hz = radio.hz;       /* not possible: back to what it is */
                radio_want_mode = radio.mode;
            }
        }
        if (radio_want_filter >= 0 && radio.mode == RADIO_FM)
            radio.filter = radio_want_filter;   /* after the mode, as radio_poll */
        tx_guard_cp_tuned(done);
    }
}

/* the operator tunes by hand (the dial, a page, the console): a request */
static void tune(uint32_t hz, int mode)
{
    radio_request(hz, mode);
    radio_turn();
}

/* ---- the golden file, read through the library from memory */
static uint8_t file[64 * 512];
static uint32_t file_n;
static uint8_t mem[1024];

static int read_block(void *ctx, uint32_t block, uint8_t *buf)
{
    (void)ctx;
    if ((block + 1) * 512 > file_n)
        return 0;
    memcpy(buf, file + block * 512, 512);
    return 1;
}

static void open_golden(void)
{
    FILE *fp = fopen(CP_GOLDEN_DIR "/own.bin", "rb");

    CHECK(fp != 0);
    if (!fp)
        exit(1);
    file_n = (uint32_t)fread(file, 1, sizeof file, fp);
    fclose(fp);
    CHECK(sbx_cp_size() <= sizeof mem);
    CHECK_EQ(sbx_cp_open(mem, sizeof mem, read_block, 0), 0);
}

static struct sbx_cp_channel ch(int n)
{
    struct sbx_cp_channel c;

    memset(&c, 0, sizeof c);
    CHECK_EQ(sbx_cp_channel(mem, (uint16_t)n, &c), 1);
    return c;
}

/* @c picked, the radio's turn after: what was not set (0xFFFF refused) */
static unsigned pick_c(const struct sbx_cp_channel *c)
{
    unsigned ns = 0xFFFF;

    CHECK_EQ(cp_tune(c, &ns), 0);
    radio_turn();
    cp_tune_watch();                    /* the remote task's turn */
    return ns;
}

static unsigned pick(int n)
{
    struct sbx_cp_channel c = ch(n);

    return pick_c(&c);
}

/* a made-up channel */
static struct sbx_cp_channel made(uint32_t rx, uint32_t tx, int mode)
{
    struct sbx_cp_channel c;

    memset(&c, 0, sizeof c);
    c.ch = 99;
    c.rx_hz = rx;
    c.tx_hz = tx;
    c.mode = (uint8_t)mode;
    format(c.name, sizeof c.name, "Made up");
    return c;
}

/* where a key-up by @src would transmit from where the radio is, as
 * radio.c radio_tx_freq: TXF_OK and *@tx, or why not */
static int tx_freq(int src, uint32_t *tx)
{
    struct duplex_tx d;

    duplex_plan(src, radio.mode, radio.hz, radio.hz, &d);
    if (txfreq_split() && txfreq_src_ok(src)) {
        d.tx_hz = radio.hz;
        d.ok = 1;
    }
    return txfreq_plan(src, radio.mode, radio.hz, d.tx_hz, radio.rit, tx);
}

/* what a key-up by @src would send, to tx_guard, as radio.c cp_sends_now */
static int last_src;
static void sends(int src)
{
    last_src = src;
    if (tx_guard_cp_asks())
        tx_guard_cp_sends(radio.mode == RADIO_FM ? tone_tx_id(&radio_tone, radio.filter != 0, 0)
                          : src != TXG_SRC_HOTSPOT && RADIO_MODE_DV(radio.mode) ? cp_tune_sends(radio.mode, src) : 0);
}

/* a key-up by @src: tx_guard's word as radio.c tx_poll asks it (Transmit
 * OFF first; a dTX/SPLIT frequency not to be had: TXG_TX_FREQ; what it
 * would send, as cp_sends_now has it; a D-STAR route dr_tx_block refuses:
 * TXG_LOCKED, said after tx_guard's here) */
static int key_src(int src)
{
    uint32_t tx = 0;
    int txf = tx_freq(src, &tx), why;

    if (tx_guard_enabled() && txf != TXF_OK)
        return TXG_TX_FREQ;
    sends(src);
    why = tx_guard_may_key(src, tx, radio.mode, 0);
    if (why == TXG_OK && radio.mode == RADIO_DV && src != TXG_SRC_HOTSPOT) {
        char ur[9], r1[9], r2[9];

        dr_fields(saved.dv_ur, saved.dv_r1, saved.dv_r2, ur, r1, r2);
        if (dr_tx_block(r1, radio.hz) != DR_TX_OK)
            return TXG_LOCKED;
    }
    return why;
}

/* the operator's PTT */
static int key_up(void)
{
    return key_src(TXG_SRC_MIC);
}

static uint32_t tx_now(void)
{
    uint32_t tx = 0;

    tx_freq(TXG_SRC_MIC, &tx);
    return tx;
}

/* radio.c tx_poll's cut and tx_on's recheck, transmitting on @tx */
static int cuts(uint32_t tx)
{
    sends(last_src);
    return tx_guard_cp_refuses(tx, radio.mode, 0);
}

/* a D-STAR field of the settings as text */
static const char *cs8(const char *f)
{
    static char t[4][DV_CS_LEN + 1];
    static int k;

    k = (k + 1) % 4;
    memcpy(t[k], f, DV_CS_LEN);
    t[k][DV_CS_LEN] = 0;
    return t[k];
}

/* UNLOCK touched twice, a second apart, on a page just opened: the last answer */
static int unlock(void)
{
    struct cp_unlock u = { 0, 0, 0, 0 };
    int r = cp_tune_unlock(&u, ms += 10000, 1);

    return r == CPU_AGAIN ? cp_tune_unlock(&u, ms += 1000, 1) : r;
}

static void power_on(void)
{
    tx_guard_init();                    /* the US plan, Transmit OFF, no lock */
    duplex_init();
    txfreq_init();
    radio.hz = 0;
}

/* a restart: what main.c card_ready reads back; Transmit ON by the operator */
static void restart_on(uint32_t hz, int mode)
{
    power_on();
    duplex_load(&saved);
    txfreq_load(&saved);
    cp_state_load(&saved);
    set_at(hz, mode);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key_up(), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_operator();
}

/* a new start with nothing locked and no channel, Transmit ON, on 146.520 */
static void fresh(void)
{
    card_n = 0;
    saved.cp_mark = 0;
    saved.cp_seq = 0;
    saved.dup_dir = 0;
    saved.split_on = saved.dtx_on = 0;
    radio.rit = 0;
    radio_want_seq++;                   /* nothing of the last test's still asked */
    radio_want_hz = radio.hz;
    radio_turn();
    restart_on(MHZ(146.52), RADIO_FM);
    dv_tx_lock_all();
}

/* the card has tx_guard's */
static int saved_is_guard(void)
{
    struct tx_guard_cp_saved g, c = on_card();

    tx_guard_cp_get(&g);
    return !memcmp(&g, &c, sizeof g);
}

/* H5, M6: a receive-only channel stays refused however the radio gets
 * there, as wide as its mode, until UNLOCK */
static void locks_stay(void)
{
    struct sbx_cp_channel c;
    uint32_t lo, hi;

    fresh();
    c = made(MHZ(146.58), 0, RADIO_FM);
    pick_c(&c);
    c = made(MHZ(146.52), MHZ(146.52), RADIO_FM);
    pick_c(&c);                                 /* another channel, its TX on */
    CHECK_EQ(key_up(), TXG_OK);
    CHECK(tx_guard_cp_locked(MHZ(146.58), RADIO_FM));
    tune(MHZ(146.58), RADIO_FM);                /* back by a band key, the dial, a memory, CI-V */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    c = made(MHZ(146.70), 0, RADIO_FM);
    pick_c(&c);                                 /* a second receive-only one */
    tune(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.70), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(cuts(MHZ(146.70)), 1);
    /* a restart, and the app kit's card_ready: both still */
    restart_on(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.70), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* off it by 10 Hz, by a kHz, up to FM's 8 kHz: the same channel */
    {
        static const int off[] = { 10, -10, 1000, -5000, 7990, -7990 };

        for (unsigned i = 0; i < sizeof off / sizeof off[0]; i++) {
            tune(MHZ(146.58) + (uint32_t)off[i], RADIO_FM);
            CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        }
    }
    tune(MHZ(146.58) + 12500, RADIO_FM);        /* the next channel: not */
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.58) - 12500, RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
    /* narrower: a USB channel is 3 kHz each side, and an FM key-up over it
     * reaches it from further */
    c = made(MHZ(144.25), 0, RADIO_USB);
    pick_c(&c);
    tune(MHZ(144.25) + 2990, RADIO_USB);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(144.25) + 5000, RADIO_USB);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(144.25) + 5000, RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* transmitting onto one from outside it: tx_hz alone refuses */
    tune(MHZ(146.52), RADIO_FM);
    CHECK_EQ(cuts(MHZ(146.52)), 0);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.70), RADIO_FM, 0), TXG_CP_RX_ONLY);
    {
        static const struct tx_guard_cp_chs none;

        tx_guard_cp_pick(1);                    /* no channel here either: the lock's word alone */
        tx_guard_cp_asked(radio_want_seq);
        tx_guard_cp_tuned(radio_want_seq);
        tx_guard_cp_back(&none);
        CHECK_EQ(tx_guard_cp_waiting(), 0);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.70), RADIO_FM, 0), TXG_CP_RX_ONLY);
        CHECK_EQ(tx_guard_may_key(TXG_SRC_MIC, MHZ(146.76), RADIO_FM, 0), TXG_OK);
    }
    /* UNLOCK: the one the radio is on, and no other */
    tune(MHZ(146.58), RADIO_FM);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_LOCK);
    CHECK_EQ(lo, MHZ(146.572));
    CHECK_EQ(hi, MHZ(146.588));
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.70), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    cp_tune_watch();
    restart_on(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.70), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
}

/* H5: receive-only channels one after another: not one let go, whatever
 * else is picked, and no other one with them */
static void locks_full(void)
{
    struct sbx_cp_channel c;

    fresh();
    for (int i = 0; i < 40; i++) {              /* 40 in 2 m and 70 cm */
        c = made(i & 1 ? MHZ(440.0) + (uint32_t)i * 200000u : MHZ(144.40) + (uint32_t)i * 50000u, 0, RADIO_FM);
        pick_c(&c);
        for (int k = 0; k <= i; k++) {
            tune(k & 1 ? MHZ(440.0) + (uint32_t)k * 200000u : MHZ(144.40) + (uint32_t)k * 50000u, RADIO_FM);
            CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        }
    }
    tune(MHZ(146.94), RADIO_FM);                /* clear of them: still the operator's */
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(saved_is_guard(), 1);
    restart_on(MHZ(144.40), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* channels no region's plan has are the first to go: refused by the
     * plan whatever happens, and the bands stay as they were */
    fresh();
    c = made(MHZ(146.58), 0, RADIO_FM);
    pick_c(&c);
    for (int i = 0; i < 20; i++) {
        c = made(MHZ(155.0) + (uint32_t)i * 100000u, 0, RADIO_FM);
        pick_c(&c);
    }
    tune(MHZ(155.0), RADIO_FM);
    CHECK(key_up() != TXG_OK);
    tune(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.61), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
    /* a list that should be there and is not (the app kit): everything,
     * until UNLOCK */
    tx_guard_cp_hold();
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(446.0), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    c = made(MHZ(146.52), MHZ(146.52), RADIO_FM);
    CHECK_EQ(pick_c(&c) & CPT_STILL, CPT_STILL);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
}

/* H1: a DV channel goes out with its own codes or not at all */
static void dv_ids(void)
{
    struct sbx_cp_channel c;
    struct dv_tx_cfg t;
    unsigned ns;
    static const struct { int mode, dvtx; } m[] = {
        { RADIO_DMR, DVTX_DMR }, { RADIO_YSF, DVTX_YSF }, { RADIO_P25, DVTX_P25 },
        { RADIO_NXDN48, DVTX_NXDN }, { RADIO_NXDN96, DVTX_NXDN }, { RADIO_M17, DVTX_M17 },
    };

    for (unsigned i = 0; i < sizeof m / sizeof m[0]; i++) {
        fresh();
        c = made(MHZ(441.0), MHZ(441.0), m[i].mode);
        c.code_a = 7;
        c.nac = 0x123;
        c.dest_kind = m[i].mode == RADIO_M17 ? SBX_CP_KIND_CALL : SBX_CP_KIND_GROUP;
        c.dest_id = 9;
        format(c.dest_text, sizeof c.dest_text, "Q1BBB");
        CHECK_EQ(dv_tx_locked(m[i].dvtx), 1);
        ns = pick_c(&c);                        /* bench-locked: the fixed codes would go out */
        CHECK_EQ(ns & (CPT_N_DV | CPT_RX_ONLY), CPT_N_DV | CPT_RX_ONLY);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        fresh();
        CHECK_EQ(dv_tx_unlock(m[i].dvtx, 1, 1), 0);
        ns = pick_c(&c);                        /* unlocked: the channel's */
        CHECK_EQ(ns, 0u);
        CHECK_EQ(key_up(), TXG_OK);
        CHECK_EQ(key_src(TXG_SRC_HOTSPOT) == TXG_OK, 0);        /* its network's codes: never the channel's */
        CHECK_EQ(cuts(MHZ(441.0)), 1);
        CHECK_EQ(key_up(), TXG_OK);
        dv_tx_lock_all();                       /* locked again since */
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        dv_tx_unlock(m[i].dvtx, 1, 1);
        CHECK_EQ(key_up(), TXG_OK);
        dv_tx_load(&t, &saved);                 /* a destination or code set by hand since */
        t.dmr_cc = 3;
        t.ysf_dgid = 3;
        t.p25_tg = 3;
        t.nxdn_grp = 3;
        t.m17_can = 3;
        dv_tx_store(&t, &saved);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        pick_c(&c);
        CHECK_EQ(key_up(), TXG_OK);
        restart_on(MHZ(441.0), m[i].mode);      /* a restart locks them (dv_tx.h) */
        dv_tx_lock_all();
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        tune(MHZ(441.0), RADIO_FM);             /* FM there, with the last FM pick's tone: not the channel's */
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        CHECK_EQ(unlock(), CPU_DONE);           /* the frequency the operator's: his FM */
        CHECK_EQ(key_up(), TXG_OK);
    }
    /* what the fixed codes are: the channel that has them goes out */
    fresh();
    c = made(MHZ(441.0), MHZ(441.0), RADIO_DMR);
    c.code_a = DV_TX_DMR_CC_FIXED;
    c.dest_kind = SBX_CP_KIND_GROUP;
    c.dest_id = DV_TX_DMR_TG_FIXED;
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(key_up(), TXG_OK);
    c.dest_kind = SBX_CP_KIND_PRIVATE;          /* the same number, a private call: not */
    CHECK_EQ(pick_c(&c) & CPT_RX_ONLY, CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a DMR repeater: its slot has no setting; receive only, unlocked too */
    for (int slot = 0; slot < 3; slot++) {
        fresh();
        dv_tx_unlock(DVTX_DMR, 1, 1);
        c = made(MHZ(442.0125), MHZ(447.0125), RADIO_DMR);
        c.code_a = 7;
        c.code_b = (uint8_t)slot;
        c.dest_kind = SBX_CP_KIND_GROUP;
        c.dest_id = 9;
        ns = pick_c(&c);
        CHECK_EQ(ns & (CPT_N_DV | CPT_RX_ONLY), CPT_N_DV | CPT_RX_ONLY);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        CHECK_EQ(unlock(), CPU_DONE);           /* the lock let go: still not as the channel says */
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    }
    dv_tx_lock_all();
}

/* H2, H4, M3, M5: a channel's TX frequency, or nothing */
static void tx_is_channels(void)
{
    static const int plain[] = { TXG_SRC_BEACON, TXG_SRC_DIGI, TXG_SRC_BBS, TXG_SRC_FT8, TXG_SRC_KEY };
    struct sbx_cp_channel c;
    unsigned ns;

    /* dTX left on: off at a pick; put on after it: refused there */
    fresh();
    radio.rit = 5000;
    txfreq_set_dtx(1);
    c = made(MHZ(146.94), MHZ(146.34), RADIO_FM);
    pick_c(&c);
    CHECK_EQ(txfreq_dtx(), 0);
    CHECK_EQ(saved.dtx_on, 0);
    CHECK_EQ(tx_now(), MHZ(146.34));
    CHECK_EQ(key_up(), TXG_OK);
    txfreq_set_dtx(1);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    txfreq_set_dtx(0);
    radio.rit = 0;
    /* SPLIT and DUP by hand there: the same; off the channel they work */
    txfreq_set_split_hz(MHZ(146.40));
    txfreq_set_split(1);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.70), RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(146.40));
    CHECK_EQ(key_up(), TXG_OK);
    txfreq_set_split(0);
    tune(MHZ(146.94), RADIO_FM);
    duplex_set(DUP_PLUS);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    duplex_set(DUP_SIMPLEX);                    /* by hand, on a shifted channel */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_OK);
    /* sources that take no shift: refused on a shifted channel, off it and
     * on a simplex one as without a code plug */
    for (unsigned i = 0; i < sizeof plain / sizeof plain[0]; i++) {
        tune(MHZ(146.94), RADIO_FM);
        CHECK_EQ(key_src(plain[i]), TXG_CP_RX_ONLY);
        CHECK_EQ(key_up(), TXG_OK);
        CHECK_EQ(cuts(MHZ(146.94)), 1);
        CHECK_EQ(cuts(MHZ(146.34)), 0);
        tune(MHZ(146.49), RADIO_FM);
        CHECK(key_src(plain[i]) != TXG_CP_RX_ONLY);
    }
    c = made(MHZ(146.52), MHZ(146.52), RADIO_FM);
    pick_c(&c);
    CHECK_EQ(key_src(TXG_SRC_KEY), TXG_OK);
    /* across the bands: receive only, for every source */
    fresh();
    c = made(MHZ(145.15), MHZ(446.0), RADIO_DV);
    format(c.dest_text, sizeof c.dest_text, "CQCQCQ");
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(key_src(TXG_SRC_DVREPLY), TXG_CP_RX_ONLY);
    c = made(MHZ(146.52), MHZ(446.0), RADIO_FM);
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(key_src(TXG_SRC_BEACON), TXG_CP_RX_ONLY);
    c = made(14200000, 7200000, RADIO_USB);
    CHECK_EQ(pick_c(&c) & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* an offset no DUP setting has (12.5 kHz, 7.6 MHz + 6.25 kHz): the channel's all the same */
    fresh();
    c = made(MHZ(146.94), MHZ(146.3275), RADIO_FM);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(tx_now(), MHZ(146.3275));
    CHECK_EQ(key_up(), TXG_OK);
    /* back on an earlier channel, however: its own shift, not the band's
     * nor the last one's (M3); a restart too for the last two */
    fresh();
    c = made(MHZ(146.80), MHZ(145.80), RADIO_FM);
    pick_c(&c);
    c = made(MHZ(147.12), MHZ(147.72), RADIO_FM);
    pick_c(&c);
    tune(MHZ(146.80), RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.80) + 10, RADIO_FM);           /* 10 Hz off: the same channel */
    CHECK_EQ(tx_now(), MHZ(145.80) + 10);
    CHECK_EQ(key_up(), TXG_OK);
    restart_on(MHZ(146.80), RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    c = made(MHZ(146.94), MHZ(146.94), RADIO_FM);       /* simplex: none of the last one's DUP */
    pick_c(&c);
    CHECK_EQ(tx_now(), MHZ(146.94));
    c = made(MHZ(147.12), MHZ(147.72), RADIO_FM);
    pick_c(&c);
    tune(MHZ(146.94), RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(146.94));
    CHECK_EQ(key_up(), TXG_OK);
    /* the operator's SPLIT frequency (M5): never the channel's, and SPLIT
     * not left on after the channel */
    fresh();
    txfreq_set_split_hz(14205000);
    txfreq_store(&saved);
    c = made(14195000, 14225000, RADIO_USB);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(tx_now(), 14225000u);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(saved.split_hz, 14205000u);
    CHECK_EQ(txfreq_split_hz(), 14205000u);
    tune(14250000, RADIO_USB);
    CHECK_EQ(tx_now(), 14250000u);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(saved.split_hz, 14205000u);
    /* below 28 MHz a simplex channel is the operator's again once another
     * is picked: SPLIT works there */
    c = made(14250000, 14250000, RADIO_USB);
    pick_c(&c);
    c = made(14300000, 14300000, RADIO_USB);
    pick_c(&c);
    tune(14250000, RADIO_USB);
    txfreq_set_split_hz(14260000);
    txfreq_set_split(1);
    CHECK_EQ(key_up(), TXG_OK);
    txfreq_set_split(0);
    /* UNLOCK on a channel whose key-up was refused: the operator's own
     * frequency again; not before one was refused */
    c = made(MHZ(146.94), MHZ(146.34), RADIO_FM);
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(unlock(), CPU_NONE);
    duplex_set(DUP_PLUS);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(tx_now(), MHZ(147.54));
    CHECK_EQ(key_up(), TXG_OK);
    duplex_set(DUP_SIMPLEX);
}

/* M1: a tone to listen for and none to send: the radio would send it */
static void tone_rx_only(void)
{
    struct sbx_cp_channel c;
    unsigned ns;

    for (int k = 0; k < 2; k++) {
        fresh();
        c = made(MHZ(146.46), MHZ(146.46), RADIO_FM);
        c.rx_sq_kind = k ? SBX_CP_SQ_DCS : SBX_CP_SQ_TONE;
        c.rx_sq_value = k ? 023 : 1000;
        ns = pick_c(&c);
        CHECK_EQ(radio_tone.mode, k ? TONE_DTCS : TONE_TSQL);   /* listened for */
        CHECK_EQ(ns & (CPT_N_TONE | CPT_RX_ONLY), CPT_N_TONE | CPT_RX_ONLY);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        c.tx_sq_kind = c.rx_sq_kind;            /* sent too: the radio's own way */
        c.tx_sq_value = c.rx_sq_value;
        fresh();
        CHECK_EQ(pick_c(&c), 0u);
        CHECK_EQ(key_up(), TXG_OK);
        c.rx_sq_kind = SBX_CP_SQ_NONE;          /* sent alone: TONE; DTCS listens as well */
        CHECK_EQ(pick_c(&c), 0u);
        CHECK_EQ(key_up(), TXG_OK);
    }
}

/* M2: a pick the radio does not carry out: refused until all it had set
 * is as it was, on the channel the radio is still on */
static void pick_refused(int overtaken)
{
    struct sbx_cp_channel a, b;
    struct settings before;
    struct tone_cfg tone;
    unsigned ns;

    fresh();
    a = made(MHZ(146.80), MHZ(145.80), RADIO_FM);
    a.tx_sq_kind = SBX_CP_SQ_TONE;
    a.tx_sq_value = 1000;
    pick_c(&a);
    before = saved;
    tone = radio_tone;
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    b = made(MHZ(147.12), MHZ(147.72), RADIO_FM);
    b.tx_sq_kind = SBX_CP_SQ_DCS;
    b.tx_sq_value = 023;
    can_set = overtaken;
    CHECK_EQ(cp_tune(&b, &ns), 0);
    CHECK_EQ(radio_tone.mode, TONE_DTCS);
    if (overtaken)
        radio_request(MHZ(146.80) + 0, RADIO_FM);       /* the dial, before the radio's turn */
    radio_turn();
    can_set = 1;
    CHECK_EQ(radio.hz, MHZ(146.80));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* its tone still set: held */
    CHECK_EQ(cp_tune(&b, &ns), -3);
    cp_tune_watch();                            /* put back */
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK(!memcmp(&radio_tone, &tone, sizeof tone));
    before.cp_seq = saved.cp_seq;               /* the count of CPLOCKS.BIN's writes goes on */
    CHECK(!memcmp(&saved, &before, sizeof saved));
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    /* a receive-only one never reached: locked all the same */
    b = made(MHZ(146.58), 0, RADIO_FM);
    can_set = overtaken;
    CHECK_EQ(cp_tune(&b, &ns), 0);
    if (overtaken)
        radio_request(MHZ(146.61), RADIO_FM);
    radio_turn();
    can_set = 1;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    cp_tune_watch();
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(saved_is_guard(), 1);
    tune(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* the DV settings, SPLIT, dTX and DUP as they were too */
    fresh();
    duplex_set(DUP_MINUS);
    txfreq_set_split_hz(MHZ(146.10));
    txfreq_set_split(1);
    duplex_store(&saved);
    txfreq_store(&saved);
    before = saved;
    b = ch(2);
    can_set = 0;
    CHECK_EQ(cp_tune(&b, &ns), 0);
    CHECK(memcmp(&saved, &before, sizeof saved) != 0);
    radio_turn();
    can_set = 1;
    cp_tune_watch();
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(txfreq_split(), 1);
    CHECK(tx_guard_cp_locked(b.rx_hz, RADIO_DMR));      /* its lock stays */
    before.cp_mark = saved.cp_mark;
    before.cp_seq = saved.cp_seq;
    CHECK(!memcmp(&saved, &before, sizeof saved));
    txfreq_set_split(0);
    duplex_set(DUP_SIMPLEX);
    /* a pick while a granted key-up waits for the LO (radio_tx.on still 0):
     * tx_on's recheck, before the PA's bias, refuses (L1) */
    fresh();
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(cp_tune(&b, &ns), 0);
    CHECK_EQ(cuts(MHZ(145.80)), 1);
    radio_turn();
    cp_tune_watch();
}

/* M4: UNLOCK is a hand's on the panel alone */
static void unlock_hand(void)
{
    struct cp_unlock u = { 0, 0, 0, 0 };
    struct sbx_cp_channel c = made(MHZ(146.58), 0, RADIO_FM);

    fresh();
    pick_c(&c);
    CHECK_EQ(cp_tune_unlock(&u, ms += 10000, 0), CPU_HAND);
    CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 0), CPU_HAND);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1), CPU_AGAIN);
    CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 0), CPU_HAND);      /* nor the second touch, nor with it */
    CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1), CPU_AGAIN);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
}

/* L3: an app reads the locks from the card: not there, no start */
static void saved_for_app(void)
{
    struct sbx_cp_channel c = made(MHZ(146.58), 0, RADIO_FM);
    struct settings older;
    unsigned ns;

    fresh();
    older = saved;
    card_err = E_CARD;
    CHECK_EQ(cp_tune_saved(), 1);               /* nothing to lose */
    pick_c(&c);
    CHECK_EQ(cp_tune_saved(), 0);               /* the card did not take it */
    CHECK_EQ(saved_is_guard(), 0);
    card_err = 0;
    CHECK_EQ(cp_tune_saved(), 1);
    CHECK_EQ(saved_is_guard(), 1);
    saved = older;                              /* an older copy of the settings over them: nothing lost */
    CHECK_EQ(cp_tune_saved(), 1);
    CHECK_EQ(saved_is_guard(), 1);
    held = 1;                                   /* the settings take nothing: on the card all the same */
    c = made(MHZ(146.61), 0, RADIO_FM);
    pick_c(&c);
    CHECK_EQ(cp_tune_saved(), 1);
    CHECK_EQ(saved_is_guard(), 1);
    held = 0;
    CHECK_EQ(cp_tune(&c, &ns), 0);              /* a pick under way */
    CHECK_EQ(cp_tune_saved(), 0);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(cp_tune_saved(), 1);
}

/* 4: a pick is on the card at the remote task's next turn, before the
 * radio is there; a write the card did not take is tried again until it
 * does; an UNLOCK is on the card as soon */
static void saved_at_once(void)
{
    struct sbx_cp_channel c = made(MHZ(146.58), 0, RADIO_FM);
    unsigned ns;
    int n;

    fresh();
    CHECK_EQ(cp_tune(&c, &ns), 0);
    cp_tune_watch();
    CHECK_EQ(saved_is_guard(), 1);
    CHECK_EQ(saved.cp_mark, CP_MARK_SAVED);
    radio_turn();
    n = card_writes;
    for (int i = 0; i < 100; i++)
        cp_tune_watch();
    CHECK(card_writes <= n + 1);                /* once, not every turn */
    card_err = E_CARD;
    c = made(MHZ(146.70), 0, RADIO_FM);
    pick_c(&c);
    CHECK_EQ(saved_is_guard(), 0);
    card_err = 0;
    host_rtos_ticks += pdMS_TO_TICKS(CP_STATE_RETRY_MS);
    cp_tune_watch();
    CHECK_EQ(saved_is_guard(), 1);
    restart_on(MHZ(146.70), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    cp_tune_watch();
    restart_on(MHZ(146.70), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
}

/* the @i'th of many channels with a shift, 12.5 kHz apart: 144.300 up (2 m,
 * sent below 146.2), then 433.000 up */
static uint32_t many(int i)
{
    return i < 100 ? MHZ(144.30) + (uint32_t)i * 12500u : MHZ(433.0) + (uint32_t)(i - 100) * 12500u;
}

static uint32_t many_tx(int i)
{
    return i < 100 ? many(i) + 600000u : i < 500 ? many(i) + 5000000u : many(i) - 5000000u;
}

static unsigned pick_on(uint32_t hz, uint32_t tx)
{
    struct sbx_cp_channel c = made(hz, tx, RADIO_FM);

    return pick_c(&c);
}

/* tuned there by hand and a key-up */
static int key_on(uint32_t hz)
{
    tune(hz, RADIO_FM);
    return key_up();
}

/* 2, C: more TX-on channels than the list holds. Each just picked sends;
 * the oldest are not known any more, so nothing is sent there (never on
 * the band's shift), which is no receive-only lock: it blocks nothing
 * else, and a real receive-only channel is let go by its own name alone.
 * A plain simplex channel needs no memory: still the operator's */
static void chans_full(void)
{
    enum { N = 1200, OLD = N - 512 };
    uint32_t lo, hi;
    int bad = 0, simplex = 0, wrong = 0, locks = 0, real = 0;

    fresh();
    pick_on(MHZ(146.46), MHZ(146.46));          /* plain simplex, the first to go */
    pick_on(MHZ(146.97), MHZ(146.97));          /* simplex where the Auto Repeater shifts */
    pick_on(MHZ(146.58), 0);                    /* the real receive-only one */
    for (int i = 0; i < N; i++) {
        pick_on(many(i), many_tx(i));
        bad += key_up() != TXG_OK || tx_now() != many_tx(i);
        simplex += key_on(MHZ(146.52)) != TXG_OK;
        real += key_on(MHZ(146.58)) != TXG_CP_RX_ONLY;
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(simplex, 0);
    CHECK_EQ(real, 0);
    for (int r = 0; r < 2; r++) {
        for (int i = 0; i < N; i++) {
            int k = key_on(many(i));

            if (i >= OLD)
                wrong += k != TXG_OK || tx_now() != many_tx(i);
            else
                wrong += k != TXG_CP_RX_ONLY || tx_guard_cp_unlocks(&lo, &hi) != TXG_CP_U_OLD;
            locks += tx_guard_cp_locked(many(i), RADIO_FM);     /* refused as an old one, not as a lock */
        }
        CHECK_EQ(wrong, 0);
        CHECK_EQ(locks, 0);
        CHECK_EQ(key_on(MHZ(146.46)), TXG_OK);
        CHECK_EQ(tx_now(), MHZ(146.46));
        CHECK_EQ(key_on(MHZ(146.97)), TXG_CP_RX_ONLY);          /* not sent on the Auto Repeater's shift */
        CHECK_EQ(key_on(MHZ(146.58)), TXG_CP_RX_ONLY);
        CHECK_EQ(key_on(MHZ(146.52)), TXG_OK);
        restart_on(MHZ(146.52), RADIO_FM);
    }
    /* off an old one by up to 2.5 kHz too, in every mode; not its neighbour */
    CHECK_EQ(key_on(many(150) + 2490), TXG_CP_RX_ONLY);
    CHECK_EQ(key_on(many(150) - 2490), TXG_CP_RX_ONLY);
    tune(many(150), RADIO_USB);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK(key_on(many(150) + 6250) == TXG_OK);
    /* UNLOCK on one: that one, and no other */
    CHECK_EQ(key_on(many(200)), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(key_on(many(199)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_on(many(201)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_on(MHZ(146.58)), TXG_CP_RX_ONLY);
    /* picked again: known again, its own shift; a pick that fails puts the
     * one it pushed out back, its shift with it */
    pick_on(many(210), many_tx(210));
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(tx_now(), many_tx(210));
    CHECK_EQ(key_on(many(OLD)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_on(many(OLD + 1)), TXG_OK);
    {
        struct sbx_cp_channel c = made(MHZ(147.12), MHZ(147.72), RADIO_FM);
        unsigned ns;

        can_set = 0;
        CHECK_EQ(cp_tune(&c, &ns), 0);
        radio_turn();
        can_set = 1;
        cp_tune_watch();
        CHECK_EQ(key_on(many(OLD + 1)), TXG_OK);
        CHECK_EQ(tx_now(), many_tx(OLD + 1));
    }
    /* the real one, by its own name */
    CHECK_EQ(key_on(MHZ(146.58)), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_LOCK);
    CHECK_EQ(lo, MHZ(146.572));
    CHECK_EQ(hi, MHZ(146.588));
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(key_on(many(100)), TXG_CP_RX_ONLY);
}

/* C: one simplex channel with a tone, 512 others after it: its tone is
 * not known any more, so refused; picked again and let go, the operator's
 * and nothing left of it. Of two locks on the dial UNLOCK names the
 * nearer one, not the newer */
static void old_tone(void)
{
    struct sbx_cp_channel c = made(MHZ(146.49), MHZ(146.49), RADIO_FM);
    uint32_t lo, hi;

    c.tx_sq_kind = SBX_CP_SQ_TONE;
    c.tx_sq_value = 1000;
    fresh();
    CHECK_EQ(pick_c(&c), 0);
    CHECK_EQ(key_up(), TXG_OK);
    for (int i = 0; i < 512; i++)
        pick_on(many(100 + i), many_tx(100 + i));
    CHECK_EQ(key_on(MHZ(146.49)), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_OLD);
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.mode = TONE_OFF;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_CHANNEL);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    pick_on(MHZ(145.0), 0);
    pick_on(MHZ(145.005), 0);
    CHECK_EQ(key_on(MHZ(145.0)), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_LOCK);
    CHECK_EQ(lo, MHZ(145.0) - 8000u);
    CHECK_EQ(unlock(), CPU_MORE);               /* the other one covers it too */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
}

/* C: many receive-only channels: each its own lock. One UNLOCK, one
 * channel; between two of them the operator's; the list full, no pick
 * until one is let go, and none lost */
static uint32_t rxo(int i)
{
    return i < 60 ? MHZ(145.60) + (uint32_t)i * 40000u : MHZ(430.0) + (uint32_t)(i - 60) * 40000u;
}

static int rxo_open(int n)
{
    int k = 0;

    for (int i = 0; i < n; i++)
        k += key_on(rxo(i)) != TXG_CP_RX_ONLY;
    return k;
}

static void rx_only_many(void)
{
    enum { N = 512 };
    struct sbx_cp_channel c;
    unsigned ns;
    uint32_t lo, hi;
    int between = 0, w;

    fresh();
    for (int i = 0; i < 100; i++)
        pick_on(rxo(i), 0);
    duplex_set_auto(DUP_AUTO_OFF);              /* where the dial is, nothing shifted onto another */
    CHECK_EQ(rxo_open(100), 0);
    for (int i = 0; i < 59; i++)
        between += key_on(rxo(i) + 20000) != TXG_OK;
    CHECK_EQ(between, 0);
    CHECK_EQ(key_on(rxo(30)), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_LOCK);
    CHECK_EQ(lo, rxo(30) - 8000);
    CHECK_EQ(hi, rxo(30) + 8000);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(rxo_open(100), 1);
    cp_tune_watch();
    restart_on(MHZ(146.52), RADIO_FM);
    duplex_set_auto(DUP_AUTO_OFF);
    CHECK_EQ(rxo_open(100), 1);
    /* beside a lock, the key-up reaching over it: UNLOCK there names that
     * one, not the newest */
    c = made(MHZ(145.0), 0, RADIO_USB);
    pick_c(&c);
    pick_on(MHZ(145.2), 0);
    CHECK_EQ(key_on(MHZ(145.0) + 5000u), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_unlocks(&lo, &hi), TXG_CP_U_LOCK);
    CHECK_EQ(lo, MHZ(145.0) - 3000u);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(key_on(MHZ(145.2)), TXG_CP_RX_ONLY);
    /* two beside each other, both there: the nearest first, said */
    pick_on(rxo(50) + 10000, 0);
    CHECK_EQ(key_on(rxo(50) + 6000), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_MORE);
    CHECK_EQ(tx_guard_cp_locked(rxo(50), RADIO_CW), 1);
    CHECK_EQ(tx_guard_cp_locked(rxo(50) + 10000, RADIO_CW), 0);
    /* the same one again, as another mode: one lock, as wide as the wider */
    c = made(rxo(50), 0, RADIO_USB);
    pick_c(&c);
    tune(rxo(50) + 7000, RADIO_CW);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(rxo(50), RADIO_FM);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
    /* full */
    fresh();
    duplex_set_auto(DUP_AUTO_OFF);
    for (int i = 0; i < N; i++)
        pick_on(rxo(i), 0);
    CHECK_EQ(rxo_open(N), 0);
    CHECK_EQ(key_on(MHZ(146.0) + 500000u), TXG_OK);
    c = made(MHZ(147.99), 0, RADIO_FM);
    w = card_writes;
    ns = 77;
    CHECK_EQ(cp_tune(&c, &ns), -4);
    CHECK_EQ(ns, 0);
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(tx_guard_cp_held(), 0);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(card_writes, w);
    CHECK_EQ(radio.hz, MHZ(146.0) + 500000u);
    CHECK_EQ(key_up(), TXG_OK);
    c = made(rxo(7), 0, RADIO_FM);              /* one it has already: no place needed */
    CHECK_EQ(cp_tune(&c, &ns), 0);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(rxo_open(N), 0);
    c = made(MHZ(155.0), 0, RADIO_FM);          /* out of every plan: refused by it, no place either */
    CHECK_EQ(cp_tune(&c, &ns), 0);
    radio_turn();
    cp_tune_watch();
    CHECK(key_up() != TXG_OK);
    CHECK_EQ(rxo_open(N), 0);
    tune(rxo(3), RADIO_FM);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(rxo_open(N), 1);
    pick_on(MHZ(147.99), 0);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(rxo_open(N), 1);
    CHECK_EQ(saved_is_guard(), 1);
    /* full of ones no plan has: they go first */
    fresh();
    for (int i = 0; i < N; i++)
        pick_on(MHZ(155.0) + (uint32_t)i * 20000u, 0);
    for (int i = 0; i < 100; i++)
        pick_on(rxo(i), 0);
    CHECK_EQ(rxo_open(100), 0);
    CHECK(key_on(MHZ(155.0)) != TXG_OK);
    /* a deny with no place for it all the same: everything, never nothing */
    fresh();
    for (int i = 0; i < N; i++)
        tx_guard_cp_deny(rxo(i), RADIO_FM);
    CHECK_EQ(tx_guard_cp_held(), 0);
    tx_guard_cp_deny(MHZ(147.99), RADIO_FM);
    CHECK_EQ(tx_guard_cp_held(), 1);
    CHECK_EQ(key_on(MHZ(146.0) + 500000u), TXG_CP_RX_ONLY);
    duplex_set_auto(DUP_AUTO_DEFAULT);
}

/* F: another program about to start: no pick and no UNLOCK that the card
 * would miss; back at the remote task's next turn if it did not start */
static void about_to_leave(void)
{
    struct sbx_cp_channel c = made(MHZ(146.61), 0, RADIO_FM);
    unsigned ns;

    fresh();
    pick_on(MHZ(146.58), 0);
    cp_tune_close();
    CHECK_EQ(cp_tune_saved(), 1);
    CHECK_EQ(cp_tune(&c, &ns), -3);
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(146.58));
    CHECK_EQ(tx_guard_cp_locked(MHZ(146.61), RADIO_FM), 0);
    CHECK_EQ(unlock(), CPU_BUSY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(saved_is_guard(), 1);
    cp_tune_watch();
    CHECK_EQ(cp_tune(&c, &ns), 0);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
}

/* what FM sends with no tone, wide: tx_guard's name for it */
static void open_id(void)
{
    struct tone_cfg none = radio_tone;

    none.mode = TONE_OFF;
    CHECK_EQ(tone_tx_id(&none, 0, 0), TXG_CP_ID_OPEN);
    CHECK(tone_tx_id(&none, 1, 0) != TXG_CP_ID_OPEN);
}

/* everything refused, a known lock with it (a file older than the last
 * change): the first UNLOCK lets go of the first alone */
static void hold_and_lock(void)
{
    fresh();
    pick_on(MHZ(146.58), 0);
    tx_guard_cp_hold();
    CHECK_EQ(key_on(MHZ(146.52)), TXG_CP_RX_ONLY);
    CHECK_EQ(key_on(MHZ(146.58)), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_MORE);               /* this one is still here */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(key_on(MHZ(146.52)), TXG_OK);
    CHECK_EQ(key_on(MHZ(146.58)), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OK);
}

/* L4: REV: the direction saved with the frequency, so the same after a
 * restart; on a channel nothing sent anywhere but its TX frequency */
static void rev(uint32_t *hz)
{
    int d = 0;

    CHECK_EQ(duplex_reverse(radio.mode, radio.hz, hz, &d), 0);
    duplex_set_reverse(radio.mode, *hz, d);
    tune(*hz, radio.mode);
    duplex_store_dir(&saved);                   /* main.c put_dials, with the frequency */
}

static void rev_restart(void)
{
    struct sbx_cp_channel c;
    uint32_t to = 0;

    fresh();
    tune(MHZ(146.94), RADIO_FM);                /* the Auto Repeater's DUP- */
    CHECK_EQ(tx_now(), MHZ(146.34));
    rev(&to);
    CHECK_EQ(to, MHZ(146.34));
    CHECK_EQ(tx_now(), MHZ(146.94));
    restart_on(to, RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(146.94));
    rev(&to);
    CHECK_EQ(to, MHZ(146.94));
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);        /* nothing left set */
    CHECK_EQ(tx_now(), MHZ(146.34));
    duplex_set_auto(DUP_AUTO_OFF);              /* set by hand: DUP- stays so */
    duplex_set(DUP_MINUS);
    rev(&to);
    CHECK_EQ(tx_now(), MHZ(146.94));
    rev(&to);
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(tx_now(), MHZ(146.34));
    c = made(MHZ(146.80), MHZ(145.80), RADIO_FM);
    pick_c(&c);
    rev(&to);
    CHECK_EQ(to, MHZ(145.80));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* listening on the input: not onto the output */
    restart_on(to, RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    rev(&to);
    CHECK_EQ(to, MHZ(146.80));
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(145.80), RADIO_FM);                /* the input by hand: simplex, the channel's TX */
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
}

/* ---- the second review (2026-12-25): what a channel sends besides its
 * frequency and DV codes */

/* an FM channel, its tone sent @dhz (0 none) */
static struct sbx_cp_channel fm_tone(uint32_t rx, uint32_t tx, int dhz)
{
    struct sbx_cp_channel c = made(rx, tx, RADIO_FM);

    if (dhz) {
        c.tx_sq_kind = SBX_CP_SQ_TONE;
        c.tx_sq_value = (uint16_t)dhz;
    }
    return c;
}

/* a D-STAR channel to @ur through @r1, @r2 ("" simplex) */
static struct sbx_cp_channel dstar(uint32_t rx, uint32_t tx, const char *ur, const char *r1, const char *r2)
{
    struct sbx_cp_channel c = made(rx, tx, RADIO_DV);

    c.dest_kind = SBX_CP_KIND_CALL;
    format(c.dest_text, sizeof c.dest_text, "%s", ur);
    format(c.rpt1, sizeof c.rpt1, "%s", r1);
    format(c.rpt2, sizeof c.rpt2, "%s", r2);
    return c;
}

/* 1: back on an earlier FM channel, the last pick's tone (or none, or a
 * DCS code, or FM narrow) is not sent there */
static void own_tone(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b = fm_tone(MHZ(147.12), MHZ(147.72), 885);

    fresh();
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    pick_c(&b);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.94), RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(146.34));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* 88.5 on A's input */
    CHECK_EQ(cuts(MHZ(146.34)), 1);
    radio_tone.ctcss = ctcss_index(1000);       /* A's own set by hand: as the channel says */
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.mode = TONE_TSQL;                /* the same sent, listened for too */
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.mode = TONE_OFF;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    radio_tone.mode = TONE_DTCS;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a channel with no tone, after one with */
    fresh();
    a = fm_tone(MHZ(146.94), MHZ(146.34), 0);
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    pick_c(&b);
    tune(MHZ(146.94), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* DCS: another code, the same code inverted */
    fresh();
    a = made(MHZ(146.94), MHZ(146.34), RADIO_FM);
    a.tx_sq_kind = SBX_CP_SQ_DCS;
    a.tx_sq_value = 023;
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.dcs_inv = 1;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    radio_tone.dcs_inv = 0;
    radio_tone.dcs = 0754;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    radio_tone.dcs = 023;
    CHECK_EQ(key_up(), TXG_OK);
    /* the width: a narrow channel, a wide one picked, back on it */
    fresh();
    a = made(MHZ(146.55), MHZ(146.55), RADIO_FM);
    a.flags = SBX_CP_FLAG_NARROW;
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    b = made(MHZ(146.52), MHZ(146.52), RADIO_FM);
    pick_c(&b);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.55), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* and over a restart, the settings' tone changed meanwhile */
    fresh();
    a = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    pick_c(&a);
    restart_on(MHZ(146.94), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.ctcss = ctcss_index(885);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    radio_tone.mode = TONE_OFF;
}

/* 1, 5: D-STAR's route is the channel's too; a repeater with an offset
 * waits for D-STAR duplex (app/dr.h): receive only, and said */
static void own_route(void)
{
    struct sbx_cp_channel a, b;
    unsigned ns;

    fresh();
    a = dstar(MHZ(145.61), MHZ(145.61), "CQCQCQ", "", "");
    b = dstar(MHZ(145.67), MHZ(145.67), "Q1BBB", "", "");
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    pick_c(&b);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(key_src(TXG_SRC_DVREPLY), TXG_CP_RX_ONLY);    /* to its caller, not the channel's UR */
    tune(MHZ(145.61), RADIO_DV);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* B's UR on A */
    CHECK_EQ(cuts(MHZ(145.61)), 1);
    memset(saved.dv_ur, 0, sizeof saved.dv_ur); /* MENU > CS: CQCQCQ again */
    CHECK_EQ(key_up(), TXG_OK);
    memcpy(saved.dv_r1, "Q1RPT  C", 8);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a repeater, its input elsewhere */
    fresh();
    a = dstar(MHZ(145.21), MHZ(144.61), "CQCQCQ", "Q1RPT  C", "Q1RPT  G");
    ns = pick_c(&a);
    CHECK(ns & CPT_RX_ONLY);
    CHECK(ns & CPT_N_RPT);
    CHECK(!memcmp(saved.dv_r1, "Q1RPT  C", 8));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(dr_tx_block("Q1RPT  C", MHZ(145.21)), DR_TX_DUPLEX);
    /* a simplex hotspot: picked here, so not "R1 not picked on DR" */
    a = dstar(MHZ(438.0125), MHZ(438.0125), "CQCQCQ", "Q1HOT  C", "Q1HOT  G");
    CHECK_EQ(pick_c(&a), 0u);
    CHECK_EQ(key_up(), TXG_OK);
    /* a pick not carried out: the hotspot chosen before is again */
    b = dstar(MHZ(438.1), MHZ(438.1), "CQCQCQ", "Q1NEW  C", "Q1NEW  G");
    can_set = 0;
    CHECK_EQ(cp_tune(&b, &ns), 0);
    radio_turn();
    can_set = 1;
    cp_tune_watch();
    CHECK_EQ(key_up(), TXG_OK);
}

/* 2: every channel picked keeps its shift over a restart, not the last two */
static void all_kept(void)
{
    static const uint32_t rx[] = { 146800, 147120, 146760, 146640, 146880, 147240, 147300, 146700, 146610, 147180, 146730, 147060 };
    struct sbx_cp_channel c;

    fresh();
    for (unsigned i = 0; i < 12; i++) {
        c = made(rx[i] * 1000, rx[i] * 1000 - 1000000, RADIO_FM);
        pick_c(&c);
    }
    for (int r = 0; r < 2; r++) {
        for (unsigned i = 0; i < 12; i++) {
            tune(rx[i] * 1000, RADIO_FM);
            CHECK(key_up() != TXG_OK || tx_now() == rx[i] * 1000 - 1000000);
            CHECK_EQ(tx_now(), rx[i] * 1000 - 1000000);
        }
        restart_on(MHZ(146.52), RADIO_FM);
    }
}

/* 6: SIMPLEX chosen by hand on a channel with a shift, and another mode
 * than the channel's: never shifted; refused */
static void by_hand(void)
{
    struct sbx_cp_channel a = made(MHZ(146.94), MHZ(146.34), RADIO_FM);

    fresh();
    pick_c(&a);
    tune(MHZ(146.94), RADIO_USB);
    CHECK_EQ(tx_now(), MHZ(146.94));            /* FM's shift not in USB */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.94), RADIO_FM);
    CHECK_EQ(tx_now(), MHZ(146.34));
    CHECK_EQ(key_up(), TXG_OK);
    duplex_set(DUP_SIMPLEX);                    /* the DUP key, the console */
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.94), 0), DUP_SIMPLEX);
    CHECK_EQ(tx_now(), MHZ(146.94));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    duplex_store(&saved);
    restart_on(MHZ(146.94), RADIO_FM);          /* and after a restart */
    CHECK_EQ(tx_now(), MHZ(146.94));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);               /* the frequency the operator's again */
    CHECK_EQ(key_up(), TXG_OK);
    pick_c(&a);                                 /* a pick: the channel's own */
    CHECK_EQ(tx_now(), MHZ(146.34));
    CHECK_EQ(key_up(), TXG_OK);
}

/* 7: two locks on one place; the settings held; a DUP, a tone set while a
 * pick was failing */
static void small_ones(void)
{
    struct sbx_cp_channel a, b;
    unsigned ns;

    fresh();
    a = made(14200000, 0, RADIO_CW);
    b = made(14200000, 0, RADIO_USB);
    pick_c(&a);
    pick_c(&b);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(tx_guard_cp_locked(14200000, RADIO_USB), 0);
    /* two that overlap, neither inside the other: said when one is let go */
    fresh();
    a = made(MHZ(144.25), 0, RADIO_USB);
    b = made(MHZ(144.254), 0, RADIO_USB);
    pick_c(&a);
    pick_c(&b);
    CHECK_EQ(unlock(), CPU_MORE);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(tx_guard_cp_any(), 0);
    /* the settings held (a settings copy loaded): the lock kept all the same */
    fresh();
    held = 1;
    a = made(MHZ(146.58), 0, RADIO_FM);
    pick_c(&a);
    held = 0;
    restart_on(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a pick the radio refuses; the operator sets DUP+ and a tone before
     * what it had set is put back */
    fresh();
    radio_tone.mode = TONE_OFF;
    a = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    can_set = 0;
    CHECK_EQ(cp_tune(&a, &ns), 0);
    radio_turn();
    can_set = 1;
    duplex_set(DUP_PLUS);
    radio_tone.mode = TONE_TONE;
    radio_tone.ctcss = ctcss_index(1230);
    cp_tune_watch();
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(radio_tone.ctcss, ctcss_index(1230));
    CHECK_EQ(radio_tone.mode, TONE_TONE);
    radio_tone.mode = TONE_OFF;
    /* a DV destination and D-STAR's UR set on their pages meanwhile */
    fresh();
    a = dstar(MHZ(145.67), MHZ(145.67), "Q1BBB", "", "");
    can_set = 0;
    CHECK_EQ(cp_tune(&a, &ns), 0);
    radio_turn();
    can_set = 1;
    memcpy(saved.dv_ur, "Q1CCC   ", 8);
    cp_tune_watch();
    CHECK(!memcmp(saved.dv_ur, "Q1CCC   ", 8));
}

int main(void)
{
    struct dv_tx_cfg t;
    struct sbx_cp_channel c;
    unsigned ns;
    int pct;

    power_on();
    cp_state_load(&saved);              /* a new card */
    dv_tx_lock_all();
    open_golden();
    set_at(MHZ(146.52), RADIO_FM);      /* where the radio starts */
    pct = tx_guard_max_power();

    /* Transmit OFF at power-on stays OFF whatever is picked */
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    pick(10);
    CHECK_EQ(radio.hz, MHZ(146.52));
    CHECK_EQ(key_up(), TXG_TX_OFF);
    pick(1);
    pick(2);
    pick(11);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key_up(), TXG_TX_OFF);     /* Transmit OFF first, as ever */
    CHECK_EQ(tx_guard_max_power(), pct);
    tune(MHZ(146.52), RADIO_FM);
    pick(10);                           /* carried out elsewhere: 11 still locked (H5) */
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));

    /* the operator turns Transmit ON (SET > Function), as on the radio */
    tx_guard_set_enabled(1);
    sets = updates = 0;

    /* 1: FM 146.940, DUP- 600 kHz (the channel's own), TSQL 100.0 */
    requests = 0;
    ns = pick(1);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(requests, 1);
    CHECK_EQ(radio.hz, MHZ(146.94));
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);        /* the operator's DUP: off; the channel's own shift */
    CHECK_EQ(duplex_dir_at(RADIO_FM, MHZ(146.94), 0), DUP_MINUS);
    CHECK_EQ(duplex_offset_at(MHZ(146.94)), 600000u);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(radio_tone.mode, TONE_TSQL);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 1000);
    CHECK_EQ(saved.tone_mode != 0, 1);  /* saved */
    CHECK_EQ(radio_want_filter, 0);     /* FM wide */
    CHECK_EQ(saved.dup_dir, 0);
    CHECK_EQ(on_card().c.ch[0].hz, MHZ(146.94));  /* the channel, saved */
    CHECK_EQ(on_card().c.ch[0].tx_hz, MHZ(146.34));
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_2M], 0);     /* the operator's offset never saved from a pick */
    CHECK_EQ(tx_now(), MHZ(146.34));
    CHECK_EQ(key_up(), TXG_OK);
    CHECK(updates >= 1);
    CHECK_EQ(sets, 0);                  /* every save through settings_update */

    /* 2: DMR 442.0125 +5 MHz, CC 1, TS 2, talk group 9: set to receive it;
     * the DV modes unlocked at the bench here (locked: dv_ids()), its slot
     * has no transmit setting, so receive only */
    for (int m = 0; m < DVTX_N; m++)
        dv_tx_unlock(m, 1, 1);
    ns = pick(2);
    CHECK_EQ(ns, (unsigned)(CPT_N_DV | CPT_RX_ONLY));
    CHECK_EQ(radio.mode, RADIO_DMR);
    CHECK_EQ(duplex_dir_at(RADIO_DMR, radio.hz, 0), DUP_PLUS);
    CHECK_EQ(tx_now(), MHZ(447.0125));
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_70CM], 0);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.dmr_cc, 1);
    CHECK_EQ(t.dmr_tg, 9u);
    CHECK_EQ(t.dmr_contact, 0u);
    CHECK_EQ(dv_filter.dmr_cc, 1);
    CHECK_EQ(dv_filter.dmr_ts, 2);
    CHECK_EQ(saved.dv_dmr_cc, 2);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    c = ch(2);                          /* the same simplex: as the channel says */
    c.rx_hz = c.tx_hz = MHZ(443.0);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(key_up(), TXG_OK);

    /* 3: D-STAR CQCQCQ through Q1RPT B; 4: linking REF999 C */
    pick(3);
    CHECK_EQ(radio.mode, RADIO_DV);
    CHECK_STR(cs8(saved.dv_ur), "CQCQCQ  ");
    CHECK_STR(cs8(saved.dv_r1), "Q1RPT  B");
    CHECK_STR(cs8(saved.dv_r2), "Q1RPT  G");
    CHECK_EQ(duplex_dir_at(RADIO_DV, radio.hz, 0), DUP_MINUS);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    ns = pick(4);                       /* its input 600 kHz away: D-STAR duplex waits (dr.h), so receive only */
    CHECK_EQ(ns, (unsigned)(CPT_N_RPT | CPT_RX_ONLY));
    CHECK_STR(cs8(saved.dv_ur), "REF999CL");
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);       /* (the list below stays short) */
    c = ch(4);                          /* the same on a simplex hotspot */
    c.rx_hz = c.tx_hz = MHZ(145.67);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_STR(cs8(saved.dv_ur), "REF999CL");
    CHECK_EQ(key_up(), TXG_OK);
    /* a D-STAR channel whose UR the radio cannot take: the last UR
     * (REF999CL) would stay, so receive only, and said */
    c = ch(4);
    c.dest_kind = SBX_CP_KIND_CALL;
    format(c.dest_text, sizeof c.dest_text, "BAD#CALL!");
    c.rx_hz = MHZ(145.15);
    c.tx_hz = MHZ(144.55);
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_ROUTE | CPT_RX_ONLY), CPT_N_ROUTE | CPT_RX_ONLY);
    CHECK_STR(cs8(saved.dv_ur), "REF999CL");
    CHECK_EQ(radio.hz, MHZ(145.15));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_lock(), MHZ(145.15));

    /* 5: YSF DG-ID 10 sent, all listened for */
    ns = pick(5);
    CHECK_EQ(ns & CPT_RX_ONLY, 0u);
    CHECK(tx_guard_cp_locked(MHZ(145.15), RADIO_DV));   /* carried out elsewhere: 145.15 still locked */
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.ysf_dgid, 10);
    CHECK_EQ(dv_filter.ysf_dgid, 0);

    /* 6: P25 NAC 293, talk group 10200 */
    pick(6);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.p25_nac, 0x293);
    CHECK_EQ(t.p25_tg, 10200);
    CHECK_EQ(dv_filter.p25_nac, 0x293);
    CHECK_EQ(key_up(), TXG_OK);

    /* 7: NXDN RAN 1, group 65000 */
    pick(7);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.nxdn_ran, 1);
    CHECK_EQ(t.nxdn_grp, 65000);
    CHECK_EQ(dv_filter.nxdn_ran, 1);

    /* 9: M17 to a call; 8: to a reflector (the hotspot's: not the radio's,
     * the last destination would stay): receive only */
    ns = pick(9);
    CHECK_EQ(ns, 0u);
    dv_tx_load(&t, &saved);
    CHECK_STR(t.m17_dst, "Q1BBB");
    CHECK_EQ(t.m17_can, 0);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(key_up(), TXG_OK);
    ns = pick(8);
    CHECK_EQ(ns & (CPT_N_DV | CPT_RX_ONLY), CPT_N_DV | CPT_RX_ONLY);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.m17_can, 5);
    CHECK_EQ(dv_filter.m17_can, 5);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* a DMR talk group out of the radio's range: the last one would stay */
    c = ch(2);
    c.dest_id = 0x7FFFFFFFu;
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_DV | CPT_RX_ONLY), CPT_N_DV | CPT_RX_ONLY);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.dmr_tg, 9u);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* 13: NFM 446.000 DCS 023 both ways: DTCS, the narrow filter */
    ns = pick(13);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(radio_tone.mode, TONE_DTCS);
    CHECK_EQ(radio_tone.dcs, 023);
    CHECK_EQ(radio_tone.dcs_inv, 0);
    CHECK_EQ(radio_want_filter, 1);
    CHECK_EQ(key_up(), TXG_OK);
    fm_filters = 0;                     /* no FM filter to choose: receive only, said */
    ns = pick(13);
    CHECK_EQ(ns & (CPT_N_NARROW | CPT_RX_ONLY), CPT_N_NARROW | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    fm_filters = 3;

    /* a tone the radio does not have: the last tone would stay */
    pick(1);
    c = ch(1);
    c.tx_sq_value = c.rx_sq_value = 777;        /* 77.7 Hz: not a standard tone */
    c.rx_hz = MHZ(146.97);
    c.tx_hz = MHZ(146.37);
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_TONE | CPT_RX_ONLY), CPT_N_TONE | CPT_RX_ONLY);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 1000);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* item 1: a shift the radio cannot set (a 23 cm satellite uplink):
     * left simplex it would key on the RX frequency, so receive only */
    pick(10);
    c = made(MHZ(436.0), MHZ(1269.0), RADIO_FM);        /* another band */
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(radio.hz, MHZ(436.0));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* 11: WFM 162.550, TX off: every key-up refused while the radio is on
     * its frequency, whatever tunes it there */
    pick(10);
    ns = pick(11);
    CHECK_EQ(ns & CPT_RX_ONLY, CPT_RX_ONLY);
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    CHECK_EQ(saved_is_guard(), 1);              /* saved (cp_tune_watch) */
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(162.55), RADIO_FM);                /* another mode there too */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_CP_RX_ONLY);    /* and every source */
    CHECK_STR(tx_guard_why_text(TXG_CP_RX_ONLY), "code plug: receive only here, or not as the channel says");
    CHECK_EQ(cuts(MHZ(162.55)), 1);             /* radio.c tx_poll's cut */
    tune(MHZ(146.52), RADIO_FM);                /* off it by hand: the operator's */
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(cuts(MHZ(146.52)), 0);
    tune(MHZ(162.55), RADIO_WFM);               /* back (a page closing, a scan, the console): */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* refused again */
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    /* a TX-on channel's frequency transmitting onto the lock: refused too */
    tune(MHZ(146.52), RADIO_FM);
    txfreq_set_split_hz(MHZ(162.55));
    txfreq_set_split(1);
    CHECK(key_up() != TXG_OK);          /* SPLIT across the bands; the lock's own word: locks_stay() */
    CHECK_EQ(cuts(MHZ(162.55)), 1);
    txfreq_set_split(0);

    /* item 2: a restart keeps it (saved), Transmit OFF again */
    tune(MHZ(162.55), RADIO_WFM);
    power_on();
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    CHECK_EQ(cp_tune_keying(), 0);
    duplex_load(&saved);
    cp_state_load(&saved);                      /* main.c card_ready */
    set_at(MHZ(162.55), RADIO_WFM);             /* the start frequency restored */
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key_up(), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.52), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
    radio_request(MHZ(162.55), RADIO_WFM);      /* back again */
    radio_turn();
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* item 4: a TX-on pick while the radio is on the lock: refused until
     * the radio is on the new channel; the lock stays (H5: a TX-on pick
     * carried out used to let it go) */
    c = ch(10);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(tx_guard_cp_waiting(), 1);
    CHECK_EQ(radio.hz, MHZ(162.55));            /* not there yet: */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* another pick before it is carried out: not now */
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), -3);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(radio.hz, MHZ(146.52));
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(162.55), RADIO_WFM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* item 3: a refused request lets nothing go, and leaves nothing stuck
     * (M2: it used to end the refusal at once, the new channel's settings
     * still in force; the receive-only one never reached was not locked) */
    pick(11);
    tune(MHZ(146.52), RADIO_FM);
    can_set = 0;
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), 0);              /* TX on, 146.940: the radio cannot go there */
    radio_turn();
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* held until put back */
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_waiting(), 0);         /* not stuck */
    CHECK(tx_guard_cp_locked(MHZ(162.55), RADIO_WFM));  /* nothing let go */
    CHECK_EQ(radio.hz, MHZ(146.52));
    c = made(MHZ(146.58), 0, RADIO_FM);         /* receive only, the radio cannot go there */
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* under way: refused */
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(key_up(), TXG_OK);                 /* 146.520: never locked */
    can_set = 1;
    tune(MHZ(162.55), RADIO_WFM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a request the operator makes while a pick is under way: the radio
     * never on the pick's channel, which is locked all the same */
    tune(MHZ(146.52), RADIO_FM);
    c = made(MHZ(146.58), 0, RADIO_FM);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    radio_request(MHZ(146.61), RADIO_FM);       /* the dial, before the radio's turn */
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(radio.hz, MHZ(146.61));
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* the same frequency picked again with its TX on: it stays receive only */
    tune(MHZ(162.55), RADIO_WFM);
    c = made(MHZ(162.55), MHZ(162.55), RADIO_FM);
    ns = pick_c(&c);
    CHECK_EQ(ns & CPT_STILL, CPT_STILL);
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* the operator's UNLOCK: never one touch, nor a run of quick ones (a
     * slip from the key above), nor two too far apart, nor one asked about
     * another lock; then it lets go (tx_guard still decides) */
    {
        struct cp_unlock u = { 0, 0, 0, 0 };

        ms = 0;                                 /* the clock at 0, as at a start */
        CHECK_EQ(cp_tune_unlock(&u, ms, 1), CPU_AGAIN);
        for (int k = 0; k < 20; k++)
            CHECK_EQ(cp_tune_unlock(&u, ms += 200, 1), CPU_AGAIN);
        CHECK_EQ(cp_tune_unlock(&u, ms += CP_UNLOCK_MAX_MS + 1, 1), CPU_AGAIN);
        CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
        u.lo = MHZ(146.572);                    /* another lock's touch */
        u.hi = MHZ(146.588);
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1), CPU_AGAIN);
        memset(&u, 0, sizeof u);                /* something else touched between */
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1), CPU_AGAIN);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1), CPU_DONE);
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000, 1) == CPU_DONE, 0);
    }
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_locked(MHZ(162.55), RADIO_WFM), 0);
    CHECK_EQ(saved_is_guard(), 1);
    CHECK(key_up() != TXG_CP_RX_ONLY);
    fresh();
    CHECK_EQ(unlock(), CPU_NONE);
    pick(11);
    c = ch(11);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(unlock(), CPU_BUSY);               /* not while a pick is under way */
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    radio_turn();

    /* the lock saved with the pick itself, before the radio is there (the
     * power off in between), at the remote task's next turn */
    tune(MHZ(146.52), RADIO_FM);
    c = made(MHZ(146.58), 0, RADIO_FM);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK(tx_guard_cp_locked(MHZ(146.58), RADIO_FM));
    cp_tune_watch();                            /* the remote task before the radio's turn */
    CHECK_EQ(saved_is_guard(), 1);
    can_set = 0;
    radio_turn();
    can_set = 1;
    cp_tune_watch();
    CHECK_EQ(saved_is_guard(), 1);
    c = ch(2);                                  /* a part of the DV settings not to be had: the same */
    c.dest_id = 0x7FFFFFFFu;
    CHECK_EQ(cp_tune(&c, &ns), 0);
    cp_tune_watch();
    CHECK_EQ(saved_is_guard(), 1);
    CHECK(tx_guard_cp_locked(c.rx_hz, RADIO_DMR));
    radio_turn();
    fresh();

    /* item 5: no pick while a transmission is under way or asked */
    pick(10);
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    requests = 0;
    c = ch(11);
    radio_tx.on = 1;
    CHECK_EQ(cp_tune(&c, &ns), -2);
    radio_tx.on = 0;
    radio_want_tx = 3;                  /* a key-up asked */
    CHECK_EQ(cp_tune(&c, &ns), -2);
    radio_want_tx = 0;
    radio_tx_hold = 1;                  /* a digital mode's tail */
    CHECK_EQ(cp_tune(&c, &ns), -2);
    radio_tx_hold = 0;
    gen_now = (const struct gen_tx_mode *)(const void *)&gen_dummy;    /* a data transmission queued */
    CHECK_EQ(cp_tune(&c, &ns), -2);
    gen_now = 0;
    CHECK_EQ(requests, 0);
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(tx_guard_cp_lock(), 0u);

    /* item 7: the channel's own offset, never the operator's: a -1 MHz
     * 2 m repeater, then 146.940 by hand with DUP-: the operator's 600 kHz */
    c = made(MHZ(146.80), MHZ(145.80), RADIO_FM);
    ns = pick_c(&c);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), 600000u);
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_2M], 0);
    tune(MHZ(146.94), RADIO_FM);
    duplex_set(DUP_MINUS);
    CHECK_EQ(tx_now(), MHZ(146.34));
    tune(MHZ(146.80), RADIO_FM);                /* back on the channel: its own again */
    CHECK_EQ(tx_now(), MHZ(145.80));
    restart_on(MHZ(146.80), RADIO_FM);          /* a restart: still its own, not the band's 600 kHz */
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(duplex_offset(DUP_BAND_2M), 600000u);

    /* item 8: a simplex channel in a repeater output range: no Auto
     * Repeater shift on it; the operator's setting as it was */
    CHECK_EQ(duplex_auto_on(), 1);              /* the US plan's default */
    c = made(MHZ(146.94), MHZ(146.94), RADIO_FM);
    ns = pick_c(&c);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(tx_now(), MHZ(146.94));
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
    tune(MHZ(146.97), RADIO_FM);                /* off it: the Auto Repeater's again */
    CHECK_EQ(tx_now(), MHZ(146.37));

    /* 12: "Out of band", FM 150.000, its TX on in the file: picked, and
     * the band plan refuses the key-up there (TXG_OUT_OF_BAND) */
    c = ch(12);
    CHECK_EQ(c.tx_hz, MHZ(150.0));
    CHECK_EQ(c.flags & SBX_CP_FLAG_TX_OFF, 0);
    ns = pick(12);
    CHECK_EQ(radio.hz, MHZ(150.0));
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
    /* the same with its TX OFF flag: receive only first */
    c.flags |= SBX_CP_FLAG_TX_OFF;
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* an output inside the band whose input is not: 147.990 with its TX on
     * 148.590: receive only, and the plan refuses that TX whatever else */
    c = made(MHZ(147.99), MHZ(148.59), RADIO_FM);
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(duplex_dir_at(RADIO_FM, radio.hz, 0), DUP_PLUS);
    CHECK_EQ(tx_now(), MHZ(148.59));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(unlock(), CPU_DONE);
    CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
    CHECK_EQ(tx_guard_max_power(), pct);        /* the power cap as it was */

    /* the settings held (a save under way): nothing of it in force, so a
     * DV channel is receive only */
    dv_tx_unlock(DVTX_DMR, 1, 1);
    c = ch(2);
    c.rx_hz = c.tx_hz = MHZ(443.0);
    held = 1;
    ns = pick_c(&c);
    CHECK_EQ(ns & CPT_RX_ONLY, CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    held = 0;
    cp_tune_watch();
    CHECK_EQ(saved_is_guard(), 1);
    pick(10);

    /* the radio cannot receive it: nothing changed */
    can_tune = 0;
    requests = 0;
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), -1);
    CHECK_EQ(requests, 0);
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    can_tune = 1;

    locks_stay();
    locks_full();
    dv_ids();
    tx_is_channels();
    tone_rx_only();
    pick_refused(0);
    pick_refused(1);
    unlock_hand();
    saved_for_app();
    saved_at_once();
    chans_full();
    old_tone();
    rx_only_many();
    about_to_leave();
    open_id();
    hold_and_lock();
    rev_restart();
    CHECK_EQ(sets, 0);                          /* settings_update only, throughout */

    sbx_cp_done(mem);
    own_tone();
    own_route();
    all_kept();
    by_hand();
    small_ones();
    return check_done("cp_tune");
}
