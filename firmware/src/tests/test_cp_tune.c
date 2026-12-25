/* A code plug channel picked (app/cp_tune.c): the golden own.bin's
 * channels (made-up data) through the library's PC build, each set
 * through the radio's own setters (duplex.c, txfreq.c, tone_sql.c,
 * dv_tx.c, dv_filter.c, dv_cs.c: the real ones), and tx_guard.c (the real
 * one) deciding every key-up after the pick, from where the radio IS
 * (radio.hz, as radio.c radio_tx_freq works it out), the radio task's
 * request handling played by radio_turn() as radio_poll does it:
 *   - Transmit stays OFF at power-on, whatever is picked;
 *   - a receive-only channel (TX off, or a part not set) is refused at
 *     every key-up on its frequency, whatever tunes the radio there, a
 *     restart too, until a later pick is carried out or UNLOCK;
 *   - nothing is let go by a refused request, a pick is never stuck;
 *   - every key-up is refused while a pick is under way;
 *   - no pick while a transmission is under way or asked;
 *   - a channel whose TX is outside the band plan is refused there
 *     (TXG_OUT_OF_BAND): the code plug never widens a band edge;
 *   - the operator's offsets and Auto Repeater never change from a pick;
 *   - the power cap is not touched; everything saved through
 *     settings_update. */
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

/* where the mic's key-up would transmit from where the radio is, as
 * radio.c radio_tx_freq: TXF_OK and *@tx, or why not */
static int tx_freq(uint32_t *tx)
{
    struct duplex_tx d;

    duplex_plan(TXG_SRC_MIC, radio.mode, radio.hz, radio.hz, &d);
    if (txfreq_split() && txfreq_src_ok(TXG_SRC_MIC)) {
        d.tx_hz = radio.hz;
        d.ok = 1;
    }
    return txfreq_plan(TXG_SRC_MIC, radio.mode, radio.hz, d.tx_hz, 0, tx);
}

/* the operator's PTT: tx_guard's word as radio.c tx_poll asks it (Transmit
 * OFF first; a dTX/SPLIT frequency not to be had: TXG_TX_FREQ) */
static int key_up(void)
{
    uint32_t tx = 0;
    int txf = tx_freq(&tx);

    if (!tx_guard_enabled())
        return tx_guard_may_key(TXG_SRC_MIC, tx, radio.mode, 0);
    if (txf != TXF_OK)
        return TXG_TX_FREQ;
    return tx_guard_may_key(TXG_SRC_MIC, tx, radio.mode, 0);
}

static uint32_t tx_now(void)
{
    uint32_t tx = 0;

    tx_freq(&tx);
    return tx;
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
    struct cp_unlock u = { 0, 0 };
    int r = cp_tune_unlock(&u, ms += 10000);

    return r == CPU_AGAIN ? cp_tune_unlock(&u, ms += 1000) : r;
}

static void power_on(void)
{
    tx_guard_init();                    /* the US plan, Transmit OFF, no lock */
    duplex_init();
    txfreq_init();
    radio.hz = 0;
}

int main(void)
{
    struct dv_tx_cfg t;
    struct sbx_cp_channel c;
    unsigned ns;
    int pct;

    power_on();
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
    pick(10);                           /* carried out: 11's lock let go */
    CHECK_EQ(tx_guard_cp_lock(), 0u);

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
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(duplex_offset_at(MHZ(146.94)), 600000u);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(radio_tone.mode, TONE_TSQL);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 1000);
    CHECK_EQ(saved.tone_mode != 0, 1);  /* saved */
    CHECK_EQ(radio_want_filter, 0);     /* FM wide */
    CHECK_EQ(saved.dup_dir != 0, 1);
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_2M], 0);     /* the operator's offset never saved from a pick */
    CHECK_EQ(tx_now(), MHZ(146.34));
    CHECK_EQ(key_up(), TXG_OK);
    CHECK(updates >= 1);
    CHECK_EQ(sets, 0);                  /* every save through settings_update */

    /* 2: DMR 442.0125 +5 MHz, CC 1, TS 2, talk group 9 */
    ns = pick(2);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(radio.mode, RADIO_DMR);
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(tx_now(), MHZ(447.0125));
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_70CM], 0);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.dmr_cc, 1);
    CHECK_EQ(t.dmr_tg, 9u);
    CHECK_EQ(t.dmr_contact, 0u);
    CHECK_EQ(dv_filter.dmr_cc, 1);
    CHECK_EQ(dv_filter.dmr_ts, 2);
    CHECK_EQ(saved.dv_dmr_cc, 2);
    CHECK_EQ(key_up(), TXG_OK);

    /* 3: D-STAR CQCQCQ through Q1RPT B; 4: linking REF999 C */
    pick(3);
    CHECK_EQ(radio.mode, RADIO_DV);
    CHECK_STR(cs8(saved.dv_ur), "CQCQCQ  ");
    CHECK_STR(cs8(saved.dv_r1), "Q1RPT  B");
    CHECK_STR(cs8(saved.dv_r2), "Q1RPT  G");
    CHECK_EQ(duplex_get(), DUP_MINUS);
    ns = pick(4);
    CHECK_EQ(ns, 0u);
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
    CHECK_EQ(tx_guard_cp_lock(), 0u);   /* carried out elsewhere: let go */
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
    c = made(MHZ(436.0), MHZ(1269.0), RADIO_FM);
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
    CHECK_EQ(saved.cp_lock_hz, MHZ(162.55));    /* saved (cp_tune_watch) */
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(162.55), RADIO_FM);                /* another mode there too */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_CP_RX_ONLY);    /* and every source */
    CHECK_STR(tx_guard_why_text(TXG_CP_RX_ONLY), "code plug channel: receive only");
    CHECK_EQ(tx_guard_cp_refuses(MHZ(162.55)), 1);  /* radio.c tx_poll's cut */
    tune(MHZ(146.52), RADIO_FM);                /* off it by hand: the operator's */
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(tx_guard_cp_refuses(MHZ(146.52)), 0);
    tune(MHZ(162.55), RADIO_WFM);               /* back (a page closing, a scan, the console): */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* refused again */
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    /* a TX-on channel's frequency transmitting onto the lock: refused too */
    tune(MHZ(146.52), RADIO_FM);
    txfreq_set_split_hz(MHZ(162.55));
    txfreq_set_split(1);
    CHECK(key_up() != TXG_OK);
    txfreq_set_split(0);

    /* item 2: a restart keeps it (saved), Transmit OFF again */
    tune(MHZ(162.55), RADIO_WFM);
    power_on();
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    duplex_load(&saved);
    cp_tune_load(&saved);                       /* main.c card_ready */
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
     * the radio is on the new channel, then let go there */
    c = ch(10);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(tx_guard_cp_waiting(), 1);
    CHECK_EQ(radio.hz, MHZ(162.55));            /* not there yet: */
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    /* another pick before it is carried out: not now */
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), -3);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(radio.hz, MHZ(146.52));
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    CHECK_EQ(saved.cp_lock_hz, 0u);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(162.55), RADIO_WFM);
    CHECK(key_up() != TXG_CP_RX_ONLY);          /* let go: tx_guard as without a code plug */

    /* item 3: a refused request lets nothing go, and leaves nothing stuck */
    pick(11);
    tune(MHZ(146.52), RADIO_FM);
    can_set = 0;
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), 0);              /* TX on, 146.940: the radio cannot go there */
    radio_turn();
    CHECK_EQ(tx_guard_cp_waiting(), 0);         /* not stuck */
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));  /* nothing let go */
    CHECK_EQ(radio.hz, MHZ(146.52));
    c = made(MHZ(146.58), 0, RADIO_FM);         /* receive only, the radio cannot go there */
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);         /* under way: refused */
    radio_turn();
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));  /* the lock as it was */
    CHECK_EQ(key_up(), TXG_OK);                 /* 146.520: never locked */
    can_set = 1;
    tune(MHZ(162.55), RADIO_WFM);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a request the operator makes while a pick is under way: the radio
     * never on the pick's channel; the lock as it was */
    tune(MHZ(146.52), RADIO_FM);
    c = made(MHZ(146.58), 0, RADIO_FM);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    radio_request(MHZ(146.61), RADIO_FM);       /* the dial, before the radio's turn */
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(146.61));
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    tune(MHZ(146.58), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);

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
        struct cp_unlock u = { 0, 0 };

        ms = 0;                                 /* the clock at 0, as at a start */
        CHECK_EQ(cp_tune_unlock(&u, ms), CPU_AGAIN);
        for (int k = 0; k < 20; k++)
            CHECK_EQ(cp_tune_unlock(&u, ms += 200), CPU_AGAIN);
        CHECK_EQ(cp_tune_unlock(&u, ms += CP_UNLOCK_MAX_MS + 1), CPU_AGAIN);
        CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
        u.hz = MHZ(146.58);
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000), CPU_AGAIN);
        memset(&u, 0, sizeof u);                /* something else touched between */
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000), CPU_AGAIN);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000), CPU_DONE);
        CHECK_EQ(cp_tune_unlock(&u, ms += 1000), CPU_NONE);
    }
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    CHECK_EQ(saved.cp_lock_hz, 0u);
    CHECK(key_up() != TXG_CP_RX_ONLY);
    c = ch(11);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(unlock(), CPU_NONE);
    radio_turn();
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(unlock(), CPU_BUSY);               /* not while a pick is under way */
    CHECK_EQ(tx_guard_cp_lock(), MHZ(162.55));
    radio_turn();

    /* the lock saved with the pick itself, before the radio is there (the
     * power off in between), and put right if the radio does not go; an
     * older copy of the settings saved over it is put right too */
    tune(MHZ(146.52), RADIO_FM);
    c = made(MHZ(146.58), 0, RADIO_FM);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(saved.cp_lock_hz, MHZ(146.58));
    cp_tune_watch();                            /* the remote task before the radio's turn */
    CHECK_EQ(saved.cp_lock_hz, MHZ(146.58));
    can_set = 0;
    radio_turn();
    can_set = 1;
    cp_tune_watch();
    CHECK_EQ(saved.cp_lock_hz, MHZ(162.55));
    saved.cp_lock_hz = 0;
    cp_tune_watch();
    CHECK_EQ(saved.cp_lock_hz, MHZ(162.55));
    c = ch(2);                                  /* a part of the DV settings not to be had: the same */
    c.dest_id = 0x7FFFFFFFu;
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(saved.cp_lock_hz, c.rx_hz);
    radio_turn();
    c = ch(1);                                  /* TX on: the lock stays saved until let go */
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK(saved.cp_lock_hz != 0);
    radio_turn();
    cp_tune_watch();
    CHECK_EQ(saved.cp_lock_hz, 0u);

    /* item 5: no pick while a transmission is under way or asked */
    tune(MHZ(146.52), RADIO_FM);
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
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), 600000u);
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_2M], 0);
    tune(MHZ(146.94), RADIO_FM);
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(tx_now(), MHZ(146.34));
    tune(MHZ(146.80), RADIO_FM);                /* back on the channel: its own again */
    CHECK_EQ(tx_now(), MHZ(145.80));
    duplex_init();                              /* a restart: still its own, not the band's 600 kHz */
    duplex_load(&saved);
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
    /* an output inside the band whose input is not: 147.990 DUP+ 600 kHz
     * transmits on 148.590, refused there */
    c = made(MHZ(147.99), MHZ(148.59), RADIO_FM);
    pick_c(&c);
    CHECK_EQ(tx_guard_cp_lock(), 0u);
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(tx_now(), MHZ(148.59));
    CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
    /* a TX across the bands: SPLIT, refused at the key-up (no cross-band split) */
    c = made(MHZ(146.52), MHZ(446.0), RADIO_FM);
    pick_c(&c);
    CHECK_EQ(txfreq_split(), 1);
    CHECK_EQ(txfreq_split_hz(), MHZ(446.0));
    CHECK_EQ(key_up(), TXG_TX_FREQ);
    CHECK_EQ(tx_guard_max_power(), pct);        /* the power cap as it was */

    /* the settings held (a save under way): nothing of it in force, so a
     * DV channel is receive only */
    held = 1;
    ns = pick(2);
    CHECK_EQ(ns & CPT_RX_ONLY, CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    held = 0;
    pick(10);

    /* the radio cannot receive it: nothing changed */
    can_tune = 0;
    requests = 0;
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), -1);
    CHECK_EQ(requests, 0);
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    can_tune = 1;
    CHECK_EQ(sets, 0);                          /* settings_update only, throughout */

    sbx_cp_done(mem);
    return check_done("cp_tune");
}
