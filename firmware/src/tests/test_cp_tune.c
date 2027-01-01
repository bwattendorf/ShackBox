/* A code plug channel (app/cp_tune.c): the golden own.bin's channels
 * (made-up data) through the library's PC build, each set through the
 * radio's own setters (duplex.c, txfreq.c, tone_sql.c, dv_tx.c,
 * dv_filter.c, dv_cs.c, dr.c: the real ones), and tx_guard.c (the real
 * one) deciding every key-up from where the radio IS (radio.hz, as radio.c
 * radio_tx_freq works it out). radio_turn() plays the radio task's part as
 * radio.c radio_poll does it (tools/test_tx_paths.py holds that text):
 *   - Transmit stays OFF at power-on, whatever is picked;
 *   - on a channel a key-up goes out as the channel says or not at all,
 *     whatever the source; a receive-only one never, whatever is changed;
 *   - off it, however, the operator's own settings are back as one whole
 *     step, the frequency kept, the mode the source's or his own; no
 *     key-up sees one's frequency with the other's settings; back on its
 *     frequency by the dial: his VFO, under every other rule;
 *   - another channel from a channel keeps the VFO's settings, not the
 *     first one's; what is changed by hand is the channel's until then;
 *   - a pick refused, overtaken or not possible leaves all as it was;
 *   - the settings file never has a channel's values, at any moment;
 *   - a start comes back to the same channel, or to the VFO and says so,
 *     nothing keying until then;
 *   - the band plan, the power cap and Busy Lockout as without one. */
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
#include "dr.h"
/* a key-up asked right as a pick is given up */
static void (*on_drop)(void);
static void drop_and_look(void)
{
    tx_guard_cp_drop();
    if (on_drop)
        on_drop();
}
#define tx_guard_cp_drop drop_and_look
#include "../app/cp_tune.c"
#undef tx_guard_cp_drop

#define MHZ(x) ((uint32_t)((x) * 1000000.0 + 0.5))

/* ---- the radio around it */
struct radio_state radio;
struct radio_tx_state radio_tx;
struct tone_cfg radio_tone;
#define radio_request requested         /* radio.c's own requests; radio_request() below counts them */
void requested(uint32_t hz, int mode);
#include "radio_req.h"
#undef radio_request
volatile int radio_want_tx, radio_tx_hold;
void (*volatile radio_cp_leave)(void);
void (*volatile settings_card)(struct settings *s);
static int requests, can_tune = 1, can_set = 1, fm_filters = 3;
static uint8_t mode_filter[RADIO_MODES];        /* the filter each mode keeps, 1.. (0: none kept) */
static struct settings saved;
static int held, updates, sets;
static const struct gen_tx_mode *gen_now;
static const char gen_dummy;

/* radio.c radio_poll's part, a turn of the radio task; @between called at
 * each place the GUI task could come in, in left() too (@in_left) */
static void (*between)(void);
static int in_left;
static void gap(void)
{
    if (between)
        between();
}

void radio_request(uint32_t hz, int mode)
{
    requests++;
    requested(hz, mode);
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

int radio_filter_ok(int mode, int f)
{
    return mode == RADIO_FM && f >= 0 && f < 3;
}

int radio_mode_filter(int mode)
{
    return mode_filter[mode] ? mode_filter[mode] - 1 : 0;
}

void radio_mode_keep(int mode, int f, int agc)
{
    (void)agc;
    if (f >= 0)
        mode_filter[mode] = (uint8_t)(f + 1);
    if (in_left)
        gap();
}

void radio_filter(int f)                /* the mode the radio is in: the DSP's too */
{
    CHECK_EQ(radio.mode, RADIO_FM);
    mode_filter[RADIO_FM] = (uint8_t)(f + 1);
    radio.filter = f;
    if (in_left)
        gap();
}

static int filter_can(int mode, int f)
{
    return radio_filter_ok(mode, f);
}

static void filter_now(int mode, int f)
{
    (void)mode;
    gap();
    radio.filter = f;
}

#include "radio_turn.h"                 /* radio.c's own request_refused, filter_take and hand_take */

const struct gen_tx_mode *gen_tx_now(void)
{
    return gen_now;
}

static void (*got)(void);               /* the other task's turn, the settings just read */
void settings_get(struct settings *s)
{
    void (*other)(void) = got;

    *s = saved;
    got = 0;
    if (other)
        other();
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
    if (in_left)
        gap();
}

int settings_held(void)
{
    return held;
}

/* the settings file as it would be written now (settings.c settings_save) */
static struct settings on_card(void)
{
    struct settings s = saved;

    if (settings_card)
        settings_card(&s);
    return s;
}

/* radio.c set_at: the radio there */
static void set_at(uint32_t hz, int mode)
{
    radio.hz = hz;
    radio.mode = mode;
    radio.filter = mode == RADIO_FM ? radio_mode_filter(RADIO_FM) : 0;
    gap();
    tx_guard_set_dial(hz);
}

/* radio.c cp_id_now, and cp_sends_now */
static uint32_t id_now(int src)
{
    if (radio.mode == RADIO_FM)
        return tone_tx_id(&radio_tone, radio.filter != 0, 0);
    return src != TXG_SRC_HOTSPOT && RADIO_MODE_DV(radio.mode) ? cp_tune_sends(radio.mode, src, 0) : 0;
}

static int last_src;
static void sends(int src)
{
    struct tx_guard_cp_ch c;

    last_src = src;
    if (tx_guard_cp_on(&c))
        tx_guard_cp_sends(id_now(src));
}

/* radio.c cp_poll */
static void cp_poll(void)
{
    if ((tx_guard_cp_away() || tx_guard_cp_failed()) && radio_cp_leave) {
        in_left = 1;
        gap();
        radio_cp_leave();
        gap();
        in_left = 0;
    }
    if (hand_take()) {
        gap();
        tx_guard_cp_hand(radio.mode, id_now(TXG_SRC_MIC), cp_tune_sends_cc());
    }
}

/* voice_radio.c voice_radio_poll, after radio_poll: FM's width as the radio
 * is on it kept in the settings */
static int put_width(struct settings *s, void *arg)
{
    if (!tx_guard_cp_settled())
        return 0;
    s->vs_filter[RADIO_FM] = *(uint8_t *)arg;
    return 1;
}

static void track(void)
{
    uint8_t f = (uint8_t)(radio.filter + 1);

    if (radio.mode == RADIO_FM && radio.filter == radio_mode_filter(RADIO_FM) && radio_want_filter < 0 && radio_filter_before < 0 && saved.vs_filter[RADIO_FM] &&
        saved.vs_filter[RADIO_FM] != f)
        settings_update(put_width, &f);
}

static unsigned done;                   /* radio.c's: the last request handled */
static void radio_turn(void)
{
    if (radio_want_seq != done) {
        struct tx_guard_cp_ch c;
        uint32_t hz;
        int mode;

        done = want_done = radio_want_seq;
        hz = radio_want_hz;
        mode = radio_want_mode;
        if (mode < 0) {
            mode = tx_guard_cp_back_mode(hz, radio.mode);
            if (!radio_mode_ok(mode, hz))
                mode = radio.mode;
        } else if ((tx_guard_cp_on(&c) && hz == c.hz && mode != c.mode) || tx_guard_cp_named(hz, mode, done)) {
            radio_cp_hand = 1;
        }
        gap();                          /* read, not there yet */
        if (hz != radio.hz || mode != radio.mode) {
            if (can_set)
                set_at(hz, mode);
            else
                request_refused(done);
        }
        gap();
        tx_guard_cp_tuned(done, radio.mode);
        gap();
    }
    if (tx_guard_cp_away() || tx_guard_cp_failed())
        cp_poll();
    gap();
    filter_take(done);
    gap();
    cp_poll();
    track();
}

/* the operator tunes: a request; @mode -1 none asked (the dial, a band key, CI-V) */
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

/* cp_list.c's one channel (tests/test_cp_list.c), from what is in the "card" */
static struct sbx_cp_channel plug[4];
static int plug_state = CPL_DONE, one_asked, one_cancelled;
int cp_list_one(uint16_t n, struct sbx_cp_channel *out)
{
    one_asked++;
    if (plug_state != CPL_DONE)
        return plug_state;
    for (unsigned i = 0; i < sizeof plug / sizeof plug[0]; i++)
        if (plug[i].ch == n) {
            *out = plug[i];
            return CPL_DONE;
        }
    return CPL_FAULT;
}

void cp_list_one_cancel(void)
{
    one_cancelled++;
}

/* @c picked, the radio's turn after: what was not set (0xFFFF refused) */
static unsigned pick_c(const struct sbx_cp_channel *c)
{
    unsigned ns = 0xFFFF;

    CHECK_EQ(cp_tune(c, &ns), 0);
    radio_turn();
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
        if (dr_tx_block(r1, radio.hz, tx) != DR_TX_OK)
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
    return tx_guard_cp_why(tx, radio.mode, 0);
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

/* the settings of own[] as text, to compare; the channel's number not */
#define OWN_N 200
static void own_of(const struct settings *s, uint8_t *b)
{
    unsigned n = 0;

    memset(b, 0, OWN_N);
    for (unsigned i = 0; i + 2 < sizeof own / sizeof own[0]; i++) {
        CHECK(n + own[i].n <= OWN_N);
        memcpy(b + n, (const char *)s + own[i].at, own[i].n);
        n += own[i].n;
    }
}

/* what is in force (radio_tone, dv_filter, DUP, SPLIT, dTX, FM's filter)
 * over @s's */
static struct settings force_of(const struct settings *s)
{
    struct settings f = *s;

    duplex_store_dir(&f);
    f.split_on = txfreq_split() ? TXF_SAVED_ON : 0;
    f.dtx_on = txfreq_dtx() ? TXF_SAVED_ON : 0;
    tone_cfg_store(&radio_tone, &f.tone_mode, &f.tone_ctcss, &f.tone_dcs, &f.tone_dcs_inv);
    dvf_store(&dv_filter, &f);
    f.vs_filter[RADIO_FM] = (uint8_t)(radio_mode_filter(RADIO_FM) + 1);
    return f;
}

/* the settings, and what is in force, are both @s's; all_is: the filter
 * the DSP has too */
static int set_is(const struct settings *s)
{
    uint8_t a[OWN_N], b[OWN_N], c[OWN_N];
    struct settings f = force_of(&saved);

    own_of(s, a);
    own_of(&saved, b);
    own_of(&f, c);
    return !memcmp(a, b, OWN_N) && !memcmp(a, c, OWN_N);
}

static int all_is(const struct settings *s)
{
    return set_is(s) && (radio.mode != RADIO_FM || radio.filter == radio_mode_filter(RADIO_FM));
}

static void power_on(void)
{
    tx_guard_init();                    /* the US plan, Transmit OFF, the VFO */
    duplex_init();
    txfreq_init();
    radio.hz = 0;
    /* cp_tune.c's own, 0 at a start */
    vfo_on = closing = homing = off_now = 0;
    memset(&was, 0, sizeof was);
    memset(&was_cur, 0, sizeof was_cur);
    radio_want_hz = 0;
    memset(&cur, 0, sizeof cur);
    memset(&home, 0, sizeof home);
    memset(mode_filter, 0, sizeof mode_filter);
    radio_cp_leave = 0;
    settings_card = 0;
    radio_cp_hand = 0;
    radio_want_filter = radio_filter_before = -1;
    done = radio_want_seq;              /* none asked */
}

/* a start with the settings file @s: what main.c card_ready reads back, the
 * radio on its frequency, the channel to come back to asked for; Transmit
 * ON by the operator */
static void start_with(const struct settings *s)
{
    struct settings f = *s;

    power_on();
    saved = f;
    duplex_load(&saved);
    txfreq_load(&saved);
    tone_cfg_load(&radio_tone, saved.tone_mode, saved.tone_ctcss, saved.tone_dcs, saved.tone_dcs_inv);
    dvf_load(&dv_filter, &saved);
    mode_filter[RADIO_FM] = (uint8_t)(fm_filter(&saved) + 1);
    dv_tx_lock_all();
    cp_tune_load(&saved, 0);
    set_at(saved.hz, saved.mode - 1);
    radio.rx = 1;
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key_up(), TXG_TX_OFF);
    tx_guard_set_enabled(1);
    tx_guard_operator();
}

/* a new start on the VFO, 146.520 FM, Transmit ON, nothing set */
static void fresh(void)
{
    memset(&saved, 0, sizeof saved);
    saved.hz = MHZ(146.52);
    saved.mode = RADIO_FM + 1;
    saved.vs_filter[RADIO_FM] = 1;
    radio.rit = 0;
    plug_state = CPL_DONE;
    memset(plug, 0, sizeof plug);
    dr_access_set("", 0, 0);
    radio_want_seq++;                   /* nothing of the last test's still asked */
    radio_want_hz = radio.hz;
    radio_want_mode = radio.mode;
    radio_turn();
    start_with(&saved);
}

/* the operator's own, none of them a channel's or a default: tone, DUP,
 * every DV code, the route, FM narrow */
static struct settings mine(void)
{
    struct dv_tx_cfg t;
    struct settings s;

    fresh();
    radio_tone.mode = TONE_TSQL;
    radio_tone.ctcss = ctcss_index(1318);
    radio_tone.dcs = 0754;
    radio_tone.dcs_inv = 1;
    duplex_set(DUP_PLUS);
    dv_tx_load(&t, &saved);
    t.dmr_tg = 31000;
    t.dmr_cc = 11;
    t.ysf_dgid = 44;
    t.p25_nac = 0x456;
    t.p25_tg = 777;
    t.nxdn_ran = 33;
    t.nxdn_grp = 888;
    t.m17_can = 9;
    format(t.m17_dst, sizeof t.m17_dst, "Q1VFO");
    dv_tx_store(&t, &saved);
    dv_filter.dmr_cc = 12;
    dv_filter.dmr_ts = 1;
    dv_filter.ysf_dgid = 55;
    dv_filter.p25_nac = 0x234;
    dv_filter.nxdn_ran = 22;
    dv_filter.m17_can = 8;
    memcpy(saved.dv_ur, "Q1OWN   ", 8);
    memcpy(saved.dv_r1, "Q1MY   C", 8);
    memcpy(saved.dv_r2, "Q1MY   G", 8);
    dr_access_set("Q1MY   C", MHZ(438.5), 0);
    radio_filter(2);
    s = force_of(&saved);
    saved = s;
    for (int m = 0; m < DVTX_N; m++)
        dv_tx_unlock(m, 1, 1);
    CHECK(all_is(&s));
    return s;
}

/* ---- the golden file's channels: what each sets, and what a key-up there
 * does */
static void golden_channels(void)
{
    struct dv_tx_cfg t;
    struct sbx_cp_channel c;
    struct settings me = mine();
    unsigned ns;
    int pct = tx_guard_max_power();

    sets = updates = requests = 0;

    /* 1: FM 146.940, DUP- 600 kHz (the channel's own), TSQL 100.0 */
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
    CHECK_EQ(radio.filter, 0);          /* FM wide */
    CHECK_EQ(saved.dup_offset_khz[DUP_BAND_2M], 0);     /* the operator's offset never saved from a pick */
    CHECK_EQ(tx_now(), MHZ(146.34));
    tx_guard_set_air(TXG_AIR_FREE, TXG_AIR_UNKNOWN);    /* its rule is CHANNEL FREE */
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(sets, 0);                  /* every save through settings_update */
    CHECK_EQ(cp_tune_channel()->ch, 1);
    CHECK_EQ(on_card().cp_ch, 1);
    CHECK_EQ(on_card().tone_ctcss, me.tone_ctcss);      /* the operator's, on the card */

    /* 2: DMR 442.0125 +5 MHz, CC 1, TS 2, talk group 9: set to receive it;
     * the DV modes unlocked at the bench here (locked: dv_ids()), its slot
     * has no transmit setting, so receive only */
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
    tx_guard_set_air(TXG_AIR_UNKNOWN, TXG_AIR_FREE);    /* its rule is COLOR CODE FREE */
    CHECK_EQ(key_up(), TXG_OK);

    /* 3: D-STAR CQCQCQ through Q1RPT B; 4: linking REF999 C */
    pick(3);
    CHECK_EQ(radio.mode, RADIO_DV);
    CHECK_STR(cs8(saved.dv_ur), "CQCQCQ  ");
    CHECK_STR(cs8(saved.dv_r1), "Q1RPT  B");
    CHECK_STR(cs8(saved.dv_r2), "Q1RPT  G");
    CHECK_EQ(duplex_dir_at(RADIO_DV, radio.hz, 0), DUP_MINUS);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    ns = pick(4);                       /* its input 600 kHz away: D-STAR duplex waits (dr.h), so receive only */
    CHECK_EQ(ns, (unsigned)(CPT_N_RPT | CPT_RX_ONLY));
    CHECK_STR(cs8(saved.dv_ur), "REF999CL");
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    c = ch(4);                          /* the same on a simplex hotspot */
    c.rx_hz = c.tx_hz = MHZ(145.67);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_STR(cs8(saved.dv_ur), "REF999CL");
    CHECK_EQ(key_up(), TXG_OK);
    /* a D-STAR channel whose UR the radio cannot take: receive only, said */
    c = ch(4);
    c.dest_kind = SBX_CP_KIND_CALL;
    format(c.dest_text, sizeof c.dest_text, "BAD#CALL!");
    c.rx_hz = c.tx_hz = MHZ(145.15);
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_ROUTE | CPT_RX_ONLY), CPT_N_ROUTE | CPT_RX_ONLY);
    CHECK_STR(cs8(saved.dv_ur), "Q1OWN   ");    /* the operator's, never the last channel's */
    CHECK_EQ(radio.hz, MHZ(145.15));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* 5: YSF DG-ID 10 sent, all listened for */
    ns = pick(5);
    CHECK_EQ(ns & CPT_RX_ONLY, 0u);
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
    CHECK_EQ(t.ysf_dgid, 44);           /* the operator's, not channel 5's */

    /* 7: NXDN RAN 1, group 65000 */
    pick(7);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.nxdn_ran, 1);
    CHECK_EQ(t.nxdn_grp, 65000);
    CHECK_EQ(dv_filter.nxdn_ran, 1);

    /* 9: M17 to a call; 8: to a reflector (the hotspot's: not the radio's):
     * receive only */
    ns = pick(9);
    CHECK_EQ(ns, 0u);
    dv_tx_load(&t, &saved);
    CHECK_STR(t.m17_dst, "Q1BBB");
    CHECK_EQ(t.m17_can, 0);
    CHECK_EQ(key_up(), TXG_OK);
    ns = pick(8);
    CHECK_EQ(ns & (CPT_N_DV | CPT_RX_ONLY), CPT_N_DV | CPT_RX_ONLY);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.m17_can, 5);
    CHECK_EQ(dv_filter.m17_can, 5);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* a DMR talk group out of the radio's range */
    c = ch(2);
    c.dest_id = 0x7FFFFFFFu;
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_DV | CPT_RX_ONLY), CPT_N_DV | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* 13: NFM 446.000 DCS 023 both ways: DTCS, the narrow filter */
    ns = pick(13);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(radio_tone.mode, TONE_DTCS);
    CHECK_EQ(radio_tone.dcs, 023);
    CHECK_EQ(radio_tone.dcs_inv, 0);
    CHECK_EQ(radio.filter, 1);
    CHECK_EQ(key_up(), TXG_OK);
    fm_filters = 0;                     /* no FM filter to choose: receive only, said */
    ns = pick(13);
    CHECK_EQ(ns & (CPT_N_NARROW | CPT_RX_ONLY), CPT_N_NARROW | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    fm_filters = 3;

    /* a tone the radio does not have */
    c = ch(1);
    c.tx_sq_value = c.rx_sq_value = 777;        /* 77.7 Hz: not a standard tone */
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_TONE | CPT_RX_ONLY), CPT_N_TONE | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* item 1: a shift the radio cannot set (a 23 cm satellite uplink):
     * left simplex it would key on the RX frequency, so receive only */
    c = made(MHZ(436.0), MHZ(1269.0), RADIO_FM);        /* another band */
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(radio.hz, MHZ(436.0));
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* 11: WFM 162.550, TX off */
    ns = pick(11);
    CHECK_EQ(ns & CPT_RX_ONLY, CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_STR(tx_guard_why_text(TXG_CP_RX_ONLY), "code plug channel: receive only");

    /* 12: "Out of band", FM 150.000, its TX on in the file: picked, and
     * the band plan refuses the key-up there (TXG_OUT_OF_BAND) */
    c = ch(12);
    CHECK_EQ(c.tx_hz, MHZ(150.0));
    pick(12);
    CHECK_EQ(radio.hz, MHZ(150.0));
    CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
    c.flags |= SBX_CP_FLAG_TX_OFF;      /* its TX OFF flag: receive only first */
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* an output inside the band whose input is not: 147.990 with its TX on 148.590 */
    c = made(MHZ(147.99), MHZ(148.59), RADIO_FM);
    ns = pick_c(&c);
    CHECK_EQ(ns & (CPT_N_SHIFT | CPT_RX_ONLY), CPT_N_SHIFT | CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    CHECK_EQ(tx_guard_max_power(), pct);        /* the power cap as it was */
    CHECK_EQ(sets, 0);
    tune(MHZ(146.52), -1);
    CHECK(all_is(&me));                 /* after all of them: the operator's own */
}

/* Transmit OFF at power-on stays OFF whatever is picked, and is said first */
static void tx_off_first(void)
{
    struct sbx_cp_channel c = ch(1);

    fresh();
    tx_guard_set_enabled(0);
    for (int n = 1; n <= 13; n++) {
        pick(n);
        CHECK_EQ(tx_guard_enabled(), 0);
        CHECK_EQ(key_up(), TXG_TX_OFF);
        CHECK_EQ(cp_tune(&c, 0), 0);            /* under way */
        CHECK_EQ(key_up(), TXG_TX_OFF);
        radio_turn();
    }
}

/* ---- LEAVING: every golden channel, to every kind of place, with and
 * without a mode asked: his settings as one, the frequency kept */
static void leaving(void)
{
    static const uint32_t to[] = { MHZ(146.52), MHZ(446.0), MHZ(14.2), MHZ(146.94) + 10, MHZ(442.0125) - 5000 };
    struct settings me;

    for (int n = 1; n <= 13; n++)
        for (unsigned k = 0; k < sizeof to / sizeof to[0]; k++)
            for (int asked = -1; asked < RADIO_MODES; asked += 3) {
                if (ch(n).rx_hz == to[k])
                    continue;
                me = mine();
                pick(n);
                CHECK_EQ(on_card().hz, MHZ(146.52));    /* the file: his VFO, whatever the radio is on */
                CHECK_EQ(on_card().mode, RADIO_FM + 1);
                CHECK_EQ(on_card().cp_ch, n);
                tune(to[k], asked);
                CHECK_EQ(radio.hz, to[k]);              /* the new frequency kept */
                CHECK_EQ(radio.mode, asked < 0 ? RADIO_FM : asked);     /* his mode, unless the source asks */
                CHECK(all_is(&me));
                CHECK(tx_guard_cp_vfo());
                CHECK(!cp_tune_channel());
                CHECK_EQ(on_card().cp_ch, 0);
                CHECK_EQ(on_card().cp_crc, 0u);
            }
    /* D-STAR's repeater chosen on the DR page is his again too */
    me = mine();
    pick(4);
    tune(MHZ(438.5), RADIO_DV);
    CHECK_EQ(dr_tx_block("Q1MY   C", MHZ(438.5), MHZ(438.5)), DR_TX_OK);
    /* the same through a second channel that chose one of its own */
    {
        struct sbx_cp_channel h = dstar(MHZ(438.0125), MHZ(438.0125), "CQCQCQ", "Q1HOT  C", "Q1HOT  G");

        me = mine();
        pick_c(&h);
        pick(10);
        tune(MHZ(438.5), RADIO_DV);
        CHECK_EQ(dr_tx_block("Q1MY   C", MHZ(438.5), MHZ(438.5)), DR_TX_OK);
        CHECK(all_is(&me));
    }
    /* its own frequency asked again, no mode with it: on it still, in its mode */
    pick(2);
    tune(ch(2).rx_hz, -1);
    CHECK_EQ(radio.mode, RADIO_DMR);
    CHECK(cp_tune_channel() && cp_tune_channel()->ch == 2);
    /* RIT does not leave it, and SPLIT, dTX and DUP of before come back */
    fresh();
    txfreq_set_split_hz(MHZ(146.40));
    txfreq_set_split(1);
    pick(10);
    CHECK_EQ(txfreq_split(), 0);
    radio.rit = 5000;
    radio_turn();
    CHECK(cp_tune_channel() != 0);
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.70), -1);
    CHECK_EQ(txfreq_split(), 1);
    CHECK_EQ(tx_now(), MHZ(146.40));
    txfreq_set_split(0);
    txfreq_set_dtx(1);
    pick(10);
    CHECK_EQ(txfreq_dtx(), 0);
    tune(MHZ(146.70), -1);
    CHECK_EQ(txfreq_dtx(), 1);
    radio.rit = 0;
}

/* AWAY from a channel nothing of it holds, back on its frequency by the
 * dial neither: his VFO, with the band plan as always */
static void away(void)
{
    struct sbx_cp_channel c = made(MHZ(146.58), 0, RADIO_FM);
    struct settings me;

    fresh();
    CHECK_EQ(pick_c(&c) & CPT_RX_ONLY, CPT_RX_ONLY);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.58) + 10, -1);                 /* one step of the dial */
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.58), -1);                      /* and back: his VFO there */
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(tx_now(), MHZ(146.58));
    CHECK(!cp_tune_channel());
    c = made(MHZ(162.55), 0, RADIO_WFM);        /* outside the band plan: refused by that */
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(162.55) + 1000, RADIO_FM);
    CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
    tune(MHZ(162.55), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
    /* a repeater channel's shift, tone and offset: none of them left */
    me = mine();
    duplex_clear();
    me.dup_dir = 0;
    c = fm_tone(MHZ(146.80), MHZ(145.80), 885);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(tx_now(), MHZ(145.80));
    CHECK_EQ(duplex_offset(DUP_BAND_2M), 600000u);      /* his offset as it is */
    tune(MHZ(146.79), -1);
    tune(MHZ(146.80), -1);
    CHECK_EQ(tx_now(), MHZ(146.20));            /* the Auto Repeater's of his */
    CHECK(all_is(&me));
    /* a simplex channel in a repeater output range: no Auto Repeater on it */
    CHECK_EQ(duplex_auto_on(), 1);
    c = made(MHZ(146.94), MHZ(146.94), RADIO_FM);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(tx_now(), MHZ(146.94));
    CHECK_EQ(duplex_auto_setting(), DUP_AUTO_DEFAULT);
    tune(MHZ(146.97), -1);
    CHECK_EQ(tx_now(), MHZ(146.37));
}

/* a channel from a channel: his settings kept, never the first one's, and
 * nothing of the first on the second */
static void from_channel(void)
{
    struct settings me = mine();
    struct sbx_cp_channel c;

    for (int a = 1; a <= 13; a++)
        for (int b = 1; b <= 13; b++) {
            struct settings one;

            me = mine();
            pick(b);
            one = saved;
            me = mine();
            pick(a);
            radio_tone.mode = TONE_OFF;         /* changed by hand on it: gone too */
            radio_cp_hand = 1;
            radio_turn();
            pick(b);
            CHECK(all_is(&one));                /* as if picked from the VFO */
            CHECK_EQ(saved.cp_ch, b);
            CHECK_EQ(on_card().hz, MHZ(146.52));
            tune(MHZ(441.3), -1);
            CHECK_EQ(radio.mode, RADIO_FM);
            CHECK(all_is(&me));
        }
    /* his VFO in another mode: that one, after two channels */
    me = mine();
    tune(14250000, RADIO_USB);
    pick(1);
    pick(3);
    tune(14100000, -1);
    CHECK_EQ(radio.mode, RADIO_USB);
    CHECK(all_is(&me));
    /* the same channel again: its own settings again */
    c = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    pick_c(&c);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.mode = TONE_OFF;
    CHECK_EQ(key_up(), TXG_CP_NOT);
    CHECK_EQ(pick_c(&c), 0u);
    CHECK_EQ(key_up(), TXG_OK);
}

/* changed BY HAND on a channel: that channel's until the next pick, in no
 * file; a receive-only one stays so */
static void by_hand(void)
{
    struct sbx_cp_channel c = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = c;
    struct settings me = mine();

    pick_c(&c);
    radio_tone.ctcss = ctcss_index(885);
    CHECK_EQ(key_up(), TXG_CP_NOT);             /* not said to be his hand yet: refused */
    radio_cp_hand = 1;                          /* the TONE key (cp_tune_tone) */
    CHECK_EQ(key_up(), TXG_CP_NOT);             /* the radio task has not taken it */
    radio_turn();
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(on_card().tone_ctcss, me.tone_ctcss);
    pick_c(&c);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 1000);
    /* the width */
    radio_want_filter = 1;
    radio_cp_hand = 1;
    radio_turn();
    CHECK_EQ(radio.filter, 1);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(on_card().vs_filter[RADIO_FM], 3);
    pick_c(&c);
    CHECK_EQ(radio.filter, 0);
    /* another mode there: his, the frequency the channel's */
    tune(MHZ(146.94), RADIO_USB);
    CHECK(cp_tune_channel() != 0);
    CHECK_EQ(tx_now(), MHZ(146.34));            /* its shift still: never simplex on a repeater */
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.94), RADIO_FM);
    CHECK_EQ(key_up(), TXG_OK);
    /* SIMPLEX: talk around, on the RX frequency */
    duplex_set(DUP_SIMPLEX);
    CHECK_EQ(tx_now(), MHZ(146.94));
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(cuts(MHZ(146.34)), TXG_OK);        /* and the channel's own is no fault */
    duplex_clear();
    CHECK_EQ(tx_now(), MHZ(146.34));
    duplex_set(DUP_SIMPLEX);
    pick_c(&c);
    CHECK_EQ(tx_now(), MHZ(146.34));            /* gone at the next pick */
    /* DUP the other way, SPLIT, dTX: never anywhere else */
    duplex_set(DUP_PLUS);
    CHECK_EQ(key_up(), TXG_CP_NOT);
    duplex_set(DUP_MINUS);                      /* the channel's own way */
    CHECK_EQ(key_up(), TXG_OK);
    duplex_clear();
    txfreq_set_split_hz(MHZ(146.40));
    txfreq_set_split(1);
    CHECK_EQ(key_up(), TXG_CP_NOT);
    txfreq_set_split(0);
    radio.rit = 5000;
    txfreq_set_dtx(1);
    CHECK_EQ(key_up(), TXG_CP_NOT);
    txfreq_set_dtx(0);
    radio.rit = 0;
    CHECK_EQ(key_up(), TXG_OK);
    tune(MHZ(146.52), -1);
    CHECK(all_is(&me));
    /* on a receive-only one, all of them: never */
    rx.flags = SBX_CP_FLAG_TX_OFF;
    pick_c(&rx);
    for (int m = 0; m < RADIO_MODES; m++) {
        tune(MHZ(146.94), m);
        CHECK(cp_tune_channel() != 0);
        for (int how = 0; how < 8; how++) {
            radio_tone.mode = how & 1 ? TONE_OFF : TONE_TONE;
            if (how & 2)
                duplex_set(DUP_SIMPLEX);
            else
                duplex_clear();
            if (how & 4)
                memcpy(saved.dv_ur, "CQCQCQ  ", 8);
            radio_cp_hand = 1;
            radio_turn();
            for (int src = 0; src < TXG_SRC_N; src++)
                CHECK(key_src(src) != TXG_OK);
            CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        }
    }
    tune(MHZ(146.52), RADIO_FM);
    CHECK(all_is(&me));
    /* a mode changed on it does not become the VFO's */
    pick_c(&c);
    tune(MHZ(146.94), RADIO_AM);
    tune(MHZ(146.52), -1);
    CHECK_EQ(radio.mode, RADIO_FM);
    /* on the VFO the flag is nothing */
    radio_cp_hand = 1;
    radio_turn();
    CHECK(tx_guard_cp_vfo());
    CHECK_EQ(key_up(), TXG_OK);
}

/* every source, on a shifted, a simplex and a receive-only channel, and a
 * D-STAR and a DMR one: out as the channel says, or refused */
static void all_sources(void)
{
    struct sbx_cp_channel c[5];

    c[0] = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    c[1] = fm_tone(MHZ(146.55), MHZ(146.55), 0);
    c[2] = made(MHZ(146.58), 0, RADIO_FM);
    c[3] = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    c[4] = made(MHZ(441.0), MHZ(441.0), RADIO_DMR);
    c[4].code_a = 7;
    c[4].dest_kind = SBX_CP_KIND_GROUP;
    c[4].dest_id = 9;
    for (int i = 0; i < 5; i++) {
        mine();
        pick_c(&c[i]);
        for (int src = 0; src < TXG_SRC_N; src++) {
            uint32_t tx = 0;
            int r = key_src(src), f = tx_freq(src, &tx);

            if (r == TXG_OK) {
                CHECK_EQ(f, TXF_OK);
                CHECK_EQ(tx, c[i].tx_hz);
                CHECK(i != 2);
                CHECK(src != TXG_SRC_HOTSPOT || i < 3);         /* its network's codes: never the channel's */
                CHECK(src != TXG_SRC_DVREPLY || i < 3);         /* to its caller, not the channel's UR */
            }
        }
        CHECK_EQ(key_up(), i == 2 ? TXG_CP_RX_ONLY : TXG_OK);
        CHECK_EQ(key_src(TXG_SRC_BEACON), i == 0 ? TXG_CP_NOT : key_src(TXG_SRC_BEACON));     /* no shift: refused */
        /* and the cut while keyed */
        key_up();
        CHECK_EQ(cuts(c[i].tx_hz) == TXG_OK, i != 2);
        CHECK(cuts(c[i].rx_hz + 5000) != TXG_OK);
    }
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
        CHECK_EQ(cuts(MHZ(441.0)), TXG_CP_NOT);
        CHECK_EQ(key_up(), TXG_OK);
        dv_tx_lock_all();                       /* locked again since */
        CHECK_EQ(key_up(), TXG_CP_NOT);
        dv_tx_unlock(m[i].dvtx, 1, 1);
        CHECK_EQ(key_up(), TXG_OK);
        dv_tx_load(&t, &saved);                 /* a destination or code changed since, by anything */
        t.dmr_cc = 3;
        t.ysf_dgid = 3;
        t.p25_tg = 3;
        t.nxdn_grp = 3;
        t.m17_can = 3;
        dv_tx_store(&t, &saved);
        CHECK_EQ(key_up(), TXG_CP_NOT);
        radio_cp_hand = 1;                      /* by hand (DV Modes): the channel's from here */
        radio_turn();
        CHECK_EQ(key_up(), TXG_OK);
        pick_c(&c);
        CHECK_EQ(key_up(), TXG_OK);
        dv_tx_load(&t, &saved);
        CHECK(t.dmr_cc != 3 && t.ysf_dgid != 3 && t.p25_tg != 3 && t.nxdn_grp != 3 && t.m17_can != 3);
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
}

/* a tone, a DCS code, a width not the channel's: refused; a tone to listen
 * for and none to send: receive only; what cannot be had: said */
static void own_tone(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b;
    static const int off[] = { 3000, 5000 };

    fresh();
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.ctcss = ctcss_index(885);
    CHECK_EQ(key_up(), TXG_CP_NOT);
    CHECK_EQ(cuts(MHZ(146.34)), TXG_CP_NOT);
    radio_tone.ctcss = ctcss_index(1000);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.mode = TONE_TSQL;                /* the same sent, listened for too */
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.mode = TONE_OFF;
    CHECK_EQ(key_up(), TXG_CP_NOT);
    radio_tone.mode = TONE_DTCS;
    CHECK_EQ(key_up(), TXG_CP_NOT);
    /* DCS: another code, the same code inverted */
    a = made(MHZ(146.94), MHZ(146.34), RADIO_FM);
    a.tx_sq_kind = SBX_CP_SQ_DCS;
    a.tx_sq_value = 023;
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tone.dcs_inv = 1;
    CHECK_EQ(key_up(), TXG_CP_NOT);
    radio_tone.dcs_inv = 0;
    radio_tone.dcs = 0754;
    CHECK_EQ(key_up(), TXG_CP_NOT);
    /* the width */
    a = made(MHZ(146.55), MHZ(146.55), RADIO_FM);
    a.flags = SBX_CP_FLAG_NARROW;
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    radio.filter = 0;
    CHECK_EQ(key_up(), TXG_CP_NOT);
    /* listened for, none sent; different ones; DCS likewise */
    for (int k = 0; k < 5; k++) {
        unsigned ns;

        b = made(MHZ(146.67), MHZ(146.07), RADIO_FM);
        b.rx_sq_kind = k == 1 || k == 3 ? SBX_CP_SQ_DCS : SBX_CP_SQ_TONE;
        b.rx_sq_value = k == 1 || k == 3 ? 023 : 1000;
        if (k >= 2)
            b.tx_sq_kind = k == 4 ? SBX_CP_SQ_DCS : SBX_CP_SQ_TONE, b.tx_sq_value = k == 4 ? 023 : 885;
        ns = pick_c(&b);
        CHECK_EQ(ns & (CPT_N_TONE | CPT_RX_ONLY), CPT_N_TONE | CPT_RX_ONLY);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    }
    for (unsigned i = 0; i < 2; i++) {          /* an offset no DUP setting has */
        a = made(MHZ(146.94), MHZ(146.34) - 12500 + (uint32_t)off[i], RADIO_FM);
        CHECK_EQ(pick_c(&a), 0u);
        CHECK_EQ(tx_now(), a.tx_hz);
        CHECK_EQ(key_up(), TXG_OK);
    }
}

/* D-STAR's route is the channel's too; a repeater with an offset waits for
 * D-STAR duplex (app/dr.h): receive only, and said */
static void own_route(void)
{
    struct sbx_cp_channel a, b;
    unsigned ns;

    fresh();
    a = dstar(MHZ(145.61), MHZ(145.61), "CQCQCQ", "", "");
    b = dstar(MHZ(145.67), MHZ(145.67), "Q1BBB", "", "");
    pick_c(&b);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(key_src(TXG_SRC_DVREPLY), TXG_CP_NOT);     /* to its caller, not the channel's UR */
    pick_c(&a);
    CHECK_EQ(key_up(), TXG_OK);
    memcpy(saved.dv_ur, "Q1BBB   ", 8);
    CHECK_EQ(key_up(), TXG_CP_NOT);
    CHECK_EQ(cuts(MHZ(145.61)), TXG_CP_NOT);
    memset(saved.dv_ur, 0, sizeof saved.dv_ur); /* CQCQCQ again */
    CHECK_EQ(key_up(), TXG_OK);
    memcpy(saved.dv_r1, "Q1RPT  C", 8);
    CHECK_EQ(key_up(), TXG_CP_NOT);
    /* a repeater, its input elsewhere */
    a = dstar(MHZ(145.21), MHZ(144.61), "CQCQCQ", "Q1RPT  C", "Q1RPT  G");
    ns = pick_c(&a);
    CHECK_EQ(ns & (CPT_RX_ONLY | CPT_N_RPT), CPT_RX_ONLY | CPT_N_RPT);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(dr_tx_block("Q1RPT  C", MHZ(145.21), MHZ(145.21)), DR_TX_DUPLEX);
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
    CHECK_EQ(key_up(), TXG_OK);
}

/* a pick the radio does not carry out (@how 0), or overtaken by the dial
 * (1), from his VFO and from a channel: refused until all it had set is as
 * it was, on what the radio is still on */
static void pick_refused(int how, int from)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b;
    struct settings me = mine(), on;
    struct sbx_cp_channel to[4];

    a.ch = 7;
    to[0] = fm_tone(MHZ(147.12), MHZ(147.72), 885);
    to[1] = made(MHZ(146.58), 0, RADIO_FM);
    to[2] = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    to[3] = made(MHZ(441.0), MHZ(441.0), RADIO_NXDN48);
    for (int i = 0; i < 4; i++) {
        b = to[i];
        me = mine();
        if (from) {
            pick_c(&a);
            if (from == 2) {                    /* a tone by hand there before: still there after */
                radio_tone.ctcss = ctcss_index(1318);
                tone_cfg_store(&radio_tone, &saved.tone_mode, &saved.tone_ctcss, &saved.tone_dcs, &saved.tone_dcs_inv);
                radio_cp_hand = 1;
                radio_turn();
            }
        }
        on = saved;
        CHECK_EQ(key_up(), TXG_OK);
        CHECK_EQ(cp_tune(&b, 0), 0);
        CHECK_EQ(key_up(), TXG_CP_WAIT);        /* under way */
        CHECK_EQ(cp_tune(&a, 0), -3);           /* another before it is carried out: not now */
        if (how)
            radio_request(MHZ(441.1), -1);
        else
            can_set = 0;
        between = 0;
        radio_turn();
        can_set = 1;
        CHECK_EQ(tx_guard_cp_waiting(), 0);
        if (how) {                              /* where the dial went: his VFO */
            CHECK_EQ(radio.hz, MHZ(441.1));
            CHECK_EQ(radio.mode, RADIO_FM);
            CHECK(tx_guard_cp_vfo());
            CHECK(all_is(&me));
            CHECK_EQ(on_card().cp_ch, 0);
        } else if (from) {
            CHECK_EQ(radio.hz, MHZ(146.94));
            CHECK_EQ(cp_tune_channel()->ch, 7);
            CHECK(all_is(&on));
            CHECK_EQ(on_card().cp_ch, 7);
            CHECK_EQ(tx_now(), MHZ(146.34));
        } else {
            CHECK_EQ(radio.hz, MHZ(146.52));
            CHECK(tx_guard_cp_vfo());
            CHECK(all_is(&me));
        }
        CHECK_EQ(key_up(), TXG_OK);
        tune(MHZ(146.52), -1);
        CHECK(all_is(&me));
        CHECK_EQ(on_card().tone_ctcss, me.tone_ctcss);
    }
}

/* no pick while a transmission is under way or asked, the settings held,
 * another program about to start, or a frequency not to be had: nothing
 * changed */
static void no_pick(void)
{
    struct sbx_cp_channel c = ch(11);
    struct settings me = mine();

    requests = 0;
    for (int from = 0; from < 2; from++) {
        if (from) {
            pick(10);
            me = saved;
            requests = 0;
        }
        for (int k = 0; k < 7; k++) {
            int want = k < 4 ? -2 : k < 6 ? -3 : -1;

            radio_tx.on = k == 0;
            radio_want_tx = k == 1 ? 3 : 0;     /* a key-up asked */
            radio_tx_hold = k == 2;             /* a digital mode's tail */
            gen_now = k == 3 ? (const struct gen_tx_mode *)(const void *)&gen_dummy : 0;     /* data queued */
            held = k == 4;                      /* a settings copy loaded, a restart due */
            if (k == 5)
                cp_tune_close();
            can_tune = k != 6;
            CHECK_EQ(cp_tune(&c, 0), want);
            radio_tx.on = radio_tx_hold = held = 0;
            gen_now = 0;
            can_tune = 1;
            cp_tune_open();
            CHECK_EQ(requests, 0);
            CHECK_EQ(tx_guard_cp_waiting(), 0);
            CHECK(all_is(&me));
            CHECK_EQ(key_up(), TXG_OK);
            CHECK_EQ(cp_tune_channel() != 0, from);
        }
    }
}

/* "nothing changes while keyed": the leaving waits (radio.c radio_poll does
 * no request while it transmits); cp_tune_leave does nothing, and says so,
 * for the page to set nothing either; nor under a pick, or half way off */
static int home_turn(void);
static void keyed_stays(void)
{
    struct settings on;
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000);

    mine();
    pick(10);
    on = saved;
    radio_tx.on = 1;
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), -2);
    CHECK(all_is(&on));
    CHECK(cp_tune_channel() != 0);
    CHECK_EQ(key_up(), TXG_OK);
    radio_tx.on = 0;
    radio_want_tx = 1;                          /* a key-up asked: the same */
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), -2);
    radio_want_tx = 0;
    can_tune = 0;
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), -1);
    can_tune = 1;
    CHECK(all_is(&on));
    CHECK_EQ(cp_tune(&a, 0), 0);                /* another pick under way */
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), -3);
    radio_turn();
    CHECK_EQ(key_up(), TXG_OK);
    set_at(MHZ(146.52), RADIO_FM);              /* retuned, the settings not back yet */
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), -3);
    cp_poll();
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);  /* his VFO: nothing to do */
    radio_tx.on = 1;
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);  /* as without a code plug */
    radio_tx.on = 0;
    /* on the way back to one: not now; after a start the page wins, on the
       frequency the radio started on too */
    pick_c(&a);
    {
        struct cp_tune_way from;
        struct settings f;

        cp_tune_from(&from);
        tune(MHZ(28.4), RADIO_CW);
        CHECK_EQ(cp_tune_home(&from, MHZ(146.94), RADIO_FM), 1);
        CHECK_EQ(cp_tune_leave(MHZ(146.94), RADIO_DV), -3);
        home_turn();
        home_turn();
        CHECK(cp_tune_channel() != 0);
        f = on_card();
        start_with(&f);
        plug[0] = a;
        CHECK_EQ(cp_tune_homing(), a.ch);
        CHECK_EQ(cp_tune_leave(MHZ(146.52), RADIO_DV), 0);
        tune(MHZ(146.52), RADIO_DV);
        home_turn();
        home_turn();
        CHECK(tx_guard_cp_vfo());
        CHECK_EQ(saved.cp_ch, 0);
        CHECK_EQ(radio.mode, RADIO_DV);
    }
}

/* a page that sets a route of its own with its frequency (DR, DV MEMORY):
 * off the channel first, so its route is not put back over */
static void page_route(void)
{
    struct settings me = mine();

    pick(1);
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
    CHECK(set_is(&me));
    CHECK_EQ(key_up(), TXG_CP_WAIT);            /* the radio is on the channel's frequency still */
    memcpy(saved.dv_ur, "Q1BBB   ", 8);
    memset(saved.dv_r1, 0, 8);
    memset(saved.dv_r2, 0, 8);
    CHECK_EQ(key_up(), TXG_CP_WAIT);
    tune(MHZ(145.61), RADIO_DV);
    CHECK(tx_guard_cp_vfo());
    CHECK_STR(cs8(saved.dv_ur), "Q1BBB   ");
    CHECK_EQ(saved.cp_ch, 0);
    CHECK_EQ(key_up(), TXG_OK);
    /* the radio refuses to go: nothing keys as the channel does not say */
    me = mine();
    pick(1);
    can_set = 0;
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
    tune(MHZ(145.61), RADIO_DV);
    can_set = 1;
    CHECK_EQ(radio.hz, MHZ(146.94));
    CHECK_EQ(key_up(), TXG_CP_NOT);             /* his tone on its frequency: no */
    tune(MHZ(146.52), -1);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK(all_is(&me));
    /* on the channel's own frequency, and on the VFO: nothing */
    pick(1);
    me = saved;
    CHECK_EQ(cp_tune_leave(MHZ(146.94), RADIO_FM), 0);
    CHECK(all_is(&me));
    CHECK(cp_tune_channel() != 0);
}

/* the transmit rule: only a yes into a no, at the key-up; never a cut */
static void rules(void)
{
    struct sbx_cp_channel f = fm_tone(MHZ(146.94), MHZ(146.34), 1000), d = made(MHZ(441.0), MHZ(441.0), RADIO_DMR), o;
    static const int air[3] = { TXG_AIR_UNKNOWN, TXG_AIR_FREE, TXG_AIR_BUSY };

    d.code_a = 7;
    d.dest_kind = SBX_CP_KIND_GROUP;
    d.dest_id = 9;
    mine();
    for (int r = 0; r < 5; r++)                 /* 3, 4: a rule not known here: as CHANNEL FREE */
        for (int a = 0; a < 3; a++)
            for (int cc = 0; cc < 3; cc++) {
                int free = a == 1 ? TXG_OK : a == 2 ? TXG_BUSY : TXG_CP_TELL;
                int code = cc == 1 ? TXG_OK : cc == 2 ? TXG_CP_CC : TXG_CP_TELL;

                tx_guard_set_air(air[a], air[cc]);
                f.tx_rule = d.tx_rule = (uint8_t)r;
                CHECK_EQ(pick_c(&f), 0u);
                for (int src = 0; src < TXG_SRC_N; src++)       /* every source that could key */
                    if (key_src(src) == TXG_OK)
                        CHECK(r == SBX_CP_RULE_ALWAYS || a == 1);
                CHECK_EQ(key_up(), r == SBX_CP_RULE_ALWAYS ? TXG_OK : free);
                CHECK_EQ(cuts(MHZ(146.34)), TXG_OK);            /* keyed already: never cut */
                CHECK_EQ(pick_c(&d), 0u);
                CHECK_EQ(key_up(), r == SBX_CP_RULE_ALWAYS ? TXG_OK : r == SBX_CP_RULE_CC_FREE ? code : free);
                CHECK_EQ(cuts(MHZ(441.0)), TXG_OK);
                /* FM by hand on the DMR channel: a color code means nothing there */
                tune(MHZ(441.0), RADIO_FM);
                CHECK_EQ(key_up(), r == SBX_CP_RULE_ALWAYS ? TXG_OK : free);
                /* never a no into a yes */
                o = f;
                o.tx_hz = 0;
                pick_c(&o);
                CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
                o = made(MHZ(150.0), MHZ(150.0), RADIO_FM);
                o.tx_rule = (uint8_t)r;
                pick_c(&o);
                CHECK_EQ(key_up(), TXG_OUT_OF_BAND);
                tune(MHZ(146.52), -1);          /* off it: none of it */
                CHECK_EQ(key_up(), TXG_OK);
            }
}

/* ---- a start */

/* the start's turns: the GUI's (cp_tune_home_poll), then the radio's */
static int home_turn(void)
{
    int r = cp_tune_home_poll();

    radio_turn();
    return r;
}

static void restart(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.58), 0, RADIO_FM);
    struct settings me = mine(), f;

    a.ch = 5;
    rx.ch = 6;
    for (int n = 0; n < 2; n++) {
        const struct sbx_cp_channel *c = n ? &rx : &a;

        me = mine();
        pick_c(c);
        f = on_card();
        CHECK_EQ(f.hz, MHZ(146.52));
        start_with(&f);
        plug[0] = *c;
        CHECK_EQ(radio.hz, MHZ(146.52));        /* his VFO, his settings, nothing keys yet */
        CHECK(all_is(&me));
        CHECK_EQ(cp_tune_homing(), c->ch);
        for (int src = 0; src < TXG_SRC_N; src++)
            CHECK(key_src(src) != TXG_OK);
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        plug_state = CPL_BUSY;                  /* CODEPLUG.BIN being checked */
        CHECK_EQ(home_turn(), CPT_HOME_NONE);
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        plug_state = CPL_DONE;
        CHECK_EQ(home_turn(), CPT_HOME_BACK);
        CHECK_EQ(cp_tune_channel()->ch, c->ch);
        CHECK_EQ(radio.hz, c->rx_hz);
        CHECK_EQ(key_up(), n ? TXG_CP_RX_ONLY : TXG_OK);
        CHECK_EQ(on_card().cp_ch, c->ch);
        CHECK_EQ(on_card().hz, MHZ(146.52));
        CHECK_EQ(cp_tune_home_poll(), CPT_HOME_NONE);
        tune(MHZ(441.3), -1);
        CHECK(all_is(&me));                     /* the VFO behind it is still his */
        /* not there, changed, no code plug, unreadable: his VFO, said */
        for (int k = 0; k < 5; k++) {
            start_with(&f);
            plug[0] = *c;
            plug_state = k == 0 ? CPL_NOPLUG : k == 1 ? CPL_FAULT : CPL_DONE;
            if (k == 2)
                plug[0].ch = 9;
            if (k == 3)
                plug[0].flags ^= SBX_CP_FLAG_TX_OFF;    /* another file's */
            if (k == 4)
                can_tune = 0;
            CHECK_EQ(key_up(), TXG_CP_WAIT);
            CHECK_EQ(home_turn(), CPT_HOME_LOST);
            can_tune = 1;
            CHECK_EQ(cp_tune_homing(), 0);
            CHECK_EQ(radio.hz, MHZ(146.52));
            CHECK(all_is(&me));
            CHECK(tx_guard_cp_vfo());
            CHECK_EQ(on_card().cp_ch, 0);
            CHECK_EQ(key_up(), TXG_OK);
            plug_state = CPL_DONE;
        }
        /* he tunes before it is there: his VFO */
        start_with(&f);
        plug_state = CPL_BUSY;
        plug[0] = *c;
        CHECK_EQ(home_turn(), CPT_HOME_NONE);
        one_cancelled = 0;
        tune(MHZ(441.3), -1);
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        CHECK_EQ(home_turn(), CPT_HOME_NONE);
        CHECK_EQ(one_cancelled, 1);
        CHECK_EQ(radio.hz, MHZ(441.3));
        CHECK_EQ(key_up(), TXG_OK);
        CHECK_EQ(on_card().cp_ch, 0);
        plug_state = CPL_DONE;
        /* another channel by hand before it is there: not now; keyed: later */
        start_with(&f);
        plug[0] = *c;
        CHECK_EQ(cp_tune(&a, 0), -3);
        radio_tx_hold = 1;
        CHECK_EQ(home_turn(), CPT_HOME_NONE);
        CHECK_EQ(cp_tune_homing(), c->ch);
        radio_tx_hold = 0;
        CHECK_EQ(key_up(), TXG_CP_WAIT);        /* still */
        CHECK_EQ(home_turn(), CPT_HOME_BACK);
        /* the settings held (a copy loaded): no channel until the restart,
           so his VFO, refused until the radio has seen to it */
        start_with(&f);
        plug[0] = *c;
        held = 1;
        CHECK_EQ(cp_tune_home_poll(), CPT_HOME_NONE);
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        radio_turn();
        CHECK_EQ(cp_tune_homing(), 0);
        CHECK(tx_guard_cp_vfo());
        CHECK_EQ(radio.hz, f.hz);
        CHECK_EQ(key_up(), TXG_OK);
        held = 0;
        /* the radio refuses it: his VFO */
        start_with(&f);
        plug[0] = *c;
        can_set = 0;
        CHECK_EQ(home_turn(), CPT_HOME_BACK);
        can_set = 1;
        CHECK(tx_guard_cp_vfo());
        CHECK(all_is(&me));
        CHECK_EQ(on_card().cp_ch, 0);
        /* an app left the radio on another frequency: off the channel */
        power_on();
        saved = f;
        cp_tune_load(&saved, 1);
        CHECK_EQ(cp_tune_homing(), 0);
        CHECK_EQ(saved.cp_ch, 0);
        CHECK(tx_guard_cp_vfo());
    }
    /* an older file, and a reset: none */
    fresh();
    CHECK_EQ(cp_tune_homing(), 0);
    CHECK_EQ(key_up(), TXG_OK);
}

/* the CRC of a channel: every part of it counts */
static void crc(void)
{
    struct sbx_cp_channel a = ch(4), b;
    uint32_t was = cp_tune_crc(&a);

    CHECK_EQ(cp_tune_crc(&a), was);
#define DIFF(what) do { b = a; what; CHECK(cp_tune_crc(&b) != was); } while (0)
    DIFF(b.rx_hz++);
    DIFF(b.tx_hz++);
    DIFF(b.dest_id++);
    DIFF(b.ch++);
    DIFF(b.nac++);
    DIFF(b.mode++);
    DIFF(b.flags ^= SBX_CP_FLAG_TX_OFF);
    DIFF(b.flags ^= SBX_CP_FLAG_NARROW);
    DIFF(b.code_a++);
    DIFF(b.code_b++);
    DIFF(b.dest_kind++);
    DIFF(b.module++);
    DIFF(b.tx_rule++);
    DIFF(b.tx_sq_kind++);
    DIFF(b.tx_sq_value++);
    DIFF(b.tx_sq_inv++);
    DIFF(b.rx_sq_kind++);
    DIFF(b.rx_sq_value++);
    DIFF(b.rx_sq_inv++);
    DIFF(b.name[0]++);
    DIFF(b.dest_text[0]++);
    DIFF(b.rpt1[7]++);
    DIFF(b.rpt2[7]++);
    memset(a.name, 'W', sizeof a.name - 1);     /* the longest texts: the last letter counts */
    memset(a.dest_text, 'W', sizeof a.dest_text - 1);
    memset(a.rpt1, 'W', sizeof a.rpt1 - 1);
    memset(a.rpt2, 'W', sizeof a.rpt2 - 1);
    was = cp_tune_crc(&a);
    DIFF(b.rpt2[7]++);
#undef DIFF
}

/* a page that had the radio for itself (the antenna sweep, EMERGENCY, the
 * scout, the reference check): back on the channel, his VFO still behind */
static void borrowed(void)
{
    struct sbx_cp_channel rx = made(MHZ(146.58), 0, RADIO_FM);
    struct settings me = mine();
    struct cp_tune_way from, vfo_way;

    cp_tune_from(&vfo_way);                     /* on the VFO: nothing */
    CHECK_EQ(vfo_way.c.ch, 0);
    CHECK_EQ(vfo_way.hz, MHZ(146.52));
    CHECK_EQ(vfo_way.mode, RADIO_FM);
    CHECK_EQ(cp_tune_home(&vfo_way, MHZ(146.52), RADIO_FM), 0);
    rx.ch = 6;
    pick_c(&rx);
    cp_tune_from(&from);
    CHECK_EQ(from.c.ch, 6);
    CHECK_EQ(from.hz, MHZ(146.58));
    tune(MHZ(28.4), RADIO_CW);
    CHECK(tx_guard_cp_vfo());
    CHECK(all_is(&me));
    tune(MHZ(50.1), RADIO_CW);
    CHECK_EQ(cp_tune_home(&from, MHZ(146.58), RADIO_FM), 1);
    CHECK_EQ(key_up(), TXG_CP_WAIT);            /* never the receive-only channel's frequency as a VFO */
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(146.58));
    CHECK_EQ(key_up(), TXG_CP_WAIT);
    CHECK_EQ(on_card().cp_ch, 0);               /* a start here: his VFO */
    one_asked = 0;
    CHECK_EQ(home_turn(), CPT_HOME_BACK);
    CHECK_EQ(one_asked, 0);                     /* no card needed */
    CHECK_EQ(cp_tune_channel()->ch, 6);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    CHECK_EQ(on_card().hz, MHZ(146.52));        /* his VFO: not where the page was */
    CHECK_EQ(on_card().mode, RADIO_FM + 1);
    tune(MHZ(146.52), -1);
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK(all_is(&me));
    /* another place asked, or no channel to go back to: a plain request */
    CHECK_EQ(cp_tune_home(&from, MHZ(146.60), RADIO_FM), 0);
    CHECK_EQ(cp_tune_home(&vfo_way, MHZ(146.58), RADIO_FM), 0);
    /* another channel picked since, and the page goes back all the same:
       as the channel it was, never the VFO on its frequency */
    pick(10);
    CHECK_EQ(cp_tune_home(&from, MHZ(146.58), RADIO_FM), 1);
    CHECK_EQ(key_up(), TXG_CP_WAIT);
    for (int i = 0; i < 3; i++)
        home_turn();
    CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 6);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    tune(MHZ(146.52), -1);
    CHECK(all_is(&me));
}

/* two have the radio at once, from two channels (the reference check goes on
 * when its page is closed; a channel is picked meanwhile, and EMERGENCY or
 * the monitor opened from there): each goes back to its own, in any order */
static void two_borrow(void)
{
    struct sbx_cp_channel a = made(MHZ(146.58), 0, RADIO_FM), b = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    struct cp_tune_way ref, emg;

    a.ch = 6;
    b.ch = 5;
    for (int order = 0; order < 4; order++) {
        struct settings me = mine();
        const struct cp_tune_way *end, *w[2] = { order & 1 ? &emg : &ref, order & 1 ? &ref : &emg };

        pick_c(&a);
        cp_tune_from(&ref);
        tune(5000000, RADIO_AM);
        pick_c(&b);
        cp_tune_from(&emg);
        CHECK_EQ(ref.c.ch, 6);
        CHECK_EQ(emg.c.ch, 5);
        tune(MHZ(145.5), RADIO_FM);
        tune(10000000, RADIO_AM);               /* the reference check's next station */
        for (int i = 0; i < 2; i++) {
            CHECK_EQ(cp_tune_home(w[i], w[i]->c.rx_hz, w[i]->mode), 1);
            CHECK_EQ(key_up(), TXG_CP_WAIT);
            for (int k = 0; k < 4 && (i || order & 2); k++)
                home_turn();
        }
        /* the last to end; both at once: the first one's way is not left half way */
        end = w[order & 2 ? 1 : 0];
        CHECK_EQ(radio.hz, end->c.rx_hz);
        CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, end->c.ch);
        CHECK_EQ(key_up(), end == &ref ? TXG_CP_RX_ONLY : TXG_OK);
        CHECK_EQ(on_card().hz, w[0] == &ref ? MHZ(146.52) : 5000000);   /* the VFO the first came home over */
        tune(MHZ(146.52), -1);
        CHECK(tx_guard_cp_vfo());
        CHECK(all_is(&me));
    }
    /* begun as a page's leaving is not carried out: on to where that went,
       never back on the channel's frequency as the VFO */
    mine();
    pick_c(&a);
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
    radio_request(MHZ(145.61), RADIO_DV);
    cp_tune_from(&emg);
    CHECK_EQ(emg.c.ch, 0);
    CHECK_EQ(emg.hz, MHZ(146.58));
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&emg, MHZ(146.58), RADIO_FM), 1);
    home_turn();
    CHECK_EQ(radio.hz, MHZ(145.61));
    CHECK_EQ(radio.mode, RADIO_DV);
    CHECK(tx_guard_cp_vfo());

    /* the first one there, its channel not picked yet, as the second ends and
       the radio cannot go to that one's: still the first one's rules */
    mine();
    pick_c(&a);
    cp_tune_from(&ref);
    pick_c(&b);
    cp_tune_from(&emg);
    CHECK_EQ(cp_tune_home(&ref, MHZ(146.58), RADIO_FM), 1);
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(146.58));
    can_set = 0;
    CHECK_EQ(cp_tune_home(&emg, MHZ(146.94), RADIO_FM), 1);
    for (int i = 0; i < 4; i++) {
        home_turn();
        CHECK(key_up() != TXG_OK);
    }
    can_set = 1;
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);

    /* begun after a start, the channel not read from the card yet: it too */
    for (int gone_first = 0; gone_first < 2; gone_first++) {
        struct settings s = mine();

        s.cp_ch = 6;
        s.cp_crc = cp_tune_crc(&a);
        plug[0] = a;
        set_at(MHZ(146.58), RADIO_FM);
        saved = s;
        plug_state = CPL_BUSY;
        cp_tune_load(&s, 0);
        cp_tune_home_poll();
        cp_tune_from(&ref);
        tune(5000000, RADIO_AM);
        if (gone_first)
            cp_tune_home_poll();                /* taken as the operator's own tuning */
        CHECK_EQ(cp_tune_home(&ref, ref.hz, ref.mode), 1);
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        home_turn();
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        plug_state = CPL_DONE;
        home_turn();
        home_turn();
        CHECK_EQ(radio.hz, MHZ(146.58));
        CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 6);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    }
}

/* a settings copy loaded (sdcard_ui.c) while on a channel: the settings are
 * held until the restart, and the channel is left all the same. DR and DV
 * MEMORY are not refused after it */
static void left_held(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    struct settings me = mine();
    struct settings copy = me;

    copy.rf_power = 1;
    pick_c(&a);
    held = 1;
    saved = copy;
    CHECK_EQ(key_up(), TXG_OK);                 /* on it still, by its rules */
    tune(MHZ(146.52), -1);
    CHECK(tx_guard_cp_vfo());
    CHECK_EQ(radio_tone.ctcss, me.tone_ctcss - 1);
    CHECK_EQ(key_up(), TXG_OK);
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
    CHECK_EQ(vfo_on, 0);
    CHECK(!memcmp(&saved, &copy, sizeof saved));        /* the copy as it was loaded */
    held = 0;
}

/* a console command's change of the tone or DUP (ui_cmd.c, a task the GUI
 * comes in between): read, then a pick or a leaving, then written. Not kept,
 * and the command is told; or kept where it was read. Never half */
static struct settings cmd_me;
static struct tone_cfg cmd_c;
static unsigned cmd_now;
static int cmd_n, cmd_read, cmd_write, cmd_r;
static char *dup_minus[] = { "-" };

static void cmd_reads(void)
{
    cmd_now = cp_tune_now();
    cmd_c = radio_tone;
    cmd_c.mode = TONE_TONE;
    cmd_c.ctcss = ctcss_index(885);
}

static void cmd_gap(void)
{
    cmd_n++;
    if (cmd_n == cmd_read)
        cmd_reads();
    if (cmd_n == cmd_write)
        cmd_r = cp_tune_tone(&cmd_c, cmd_now);
}

static void commands(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b = made(MHZ(146.55), MHZ(146.55), RADIO_FM);
    int r, d = 0, refused = 0, kept = 0;

    for (int how = 0; how < 9; how++) {
        struct settings me = mine(), was_on;
        struct tone_cfg was_tone;
        int dup;

        if (how >= 2)
            pick_c(&a);
        if (how >= 4)
            tune(MHZ(146.52), -1), pick_c(&a);
        cmd_reads();
        switch (how) {
        case 1: pick_c(&a); break;                      /* read on the VFO, then a pick */
        case 3: tune(MHZ(146.52), -1); break;           /* read on the channel, then off it */
        case 4: pick_c(&b); break;                      /* another channel */
        case 5: radio_request(MHZ(146.52), -1); break;  /* the retune asked, not carried out */
        case 6: CHECK_EQ(cp_tune(&b, 0), 0); break;     /* a pick under way */
        case 7: CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0); radio_request(MHZ(145.61), RADIO_DV); break;
        case 8: tune(MHZ(146.52), -1); pick_c(&a); break;       /* off and on again */
        }
        was_on = saved;
        was_tone = radio_tone;
        dup = duplex_get();
        requests = 0;
        r = -9;
        if (how == 0 || how == 2) {                     /* nothing between: kept, where it was read */
            CHECK_EQ(cp_tune_tone(&cmd_c, cmd_now), 0);
            CHECK(!memcmp(&radio_tone, &cmd_c, sizeof cmd_c));
            CHECK_EQ(saved.tone_ctcss, ctcss_index(885) + 1);
            CHECK_EQ(cp_tune_dup(1, dup_minus, cmd_now, &r), 0);
            CHECK_EQ(r, DUP_CMD_SET);
            CHECK_EQ(duplex_get(), DUP_MINUS);
            CHECK_EQ(cp_tune_dup(0, 0, cmd_now, &r), 0);
            CHECK_EQ(r, DUP_CMD_SHOW);
            if (how) {                                  /* by hand on the channel: gone when it is left */
                CHECK_EQ(on_card().tone_ctcss, me.tone_ctcss);
                tune(MHZ(146.52), -1);
                CHECK(all_is(&me));
            } else {
                CHECK_EQ(cp_tune_dup_rev(RADIO_DV, MHZ(146.0), DUP_PLUS, cmd_now), 0);
                CHECK_EQ(requests, 1);
                CHECK_EQ(duplex_get(), DUP_PLUS);
            }
            continue;
        }
        CHECK_EQ(cp_tune_tone(&cmd_c, cmd_now), -3);
        CHECK_EQ(cp_tune_dup(1, dup_minus, cmd_now, &r), -3);
        CHECK_EQ(r, -9);
        CHECK_EQ(cp_tune_dup_rev(RADIO_FM, MHZ(146.0), DUP_PLUS, cmd_now), -3);
        CHECK(!memcmp(&was_on, &saved, sizeof saved));
        CHECK(!memcmp(&was_tone, &radio_tone, sizeof was_tone));
        CHECK_EQ(duplex_get(), dup);
        CHECK_EQ(requests, 0);
        if (how == 5) {                                 /* behind a transmission: another reason */
            radio_tx.on = 1;
            CHECK_EQ(cp_tune_tone(&cmd_c, cp_tune_now()), -2);
            radio_tx.on = 0;
        }
        radio_turn();
        tune(MHZ(146.52), RADIO_FM);
        CHECK(all_is(&me));
        d++;
    }
    CHECK_EQ(d, 7);
    a.tx_sq_kind = a.rx_sq_kind = SBX_CP_SQ_DCS;        /* another code than his: read half way, it shows */
    a.tx_sq_value = a.rx_sq_value = 023;
    /* read and written at any two moments of the radio's turn off the
       channel, or before and after it */
    for (cmd_read = 0; cmd_read < 14; cmd_read++)
        for (cmd_write = cmd_read; cmd_write < 14; cmd_write++) {
            cmd_me = mine();
            pick_c(&a);
            CHECK_EQ(radio_tone.dcs, 023);
            cmd_n = -1;
            cmd_r = -9;
            radio_request(MHZ(146.52), -1);
            cmd_gap();
            between = cmd_gap;
            radio_turn();
            between = 0;
            while (cmd_n < cmd_write)
                cmd_gap();
            CHECK(tx_guard_cp_vfo());
            if (cmd_r) {
                CHECK_EQ(cmd_r, -3);
                CHECK(all_is(&cmd_me));                 /* told, and nothing of it */
                refused++;
            } else {
                CHECK(!memcmp(&radio_tone, &cmd_c, sizeof cmd_c));
                CHECK(radio_tone.dcs == 0754 && radio_tone.dcs_inv);  /* built on his own */
                CHECK_EQ(saved.tone_ctcss, ctcss_index(885) + 1);
                kept++;
            }
        }
    CHECK(refused > 40 && kept > 1);
}

/* a page ends at any moment of the radio's turn that takes it off the
 * channel, and a page's start and end in any gap: the way home is known.
 * Never the VFO on the receive-only channel's frequency */
static int gap_at, gap_n, gap_polls, gap_hit;
static struct cp_tune_way gap_from;
static uint32_t gap_hz;
static void end_here(void)
{
    if (++gap_n != gap_at)
        return;
    between = 0;
    gap_hit = 1;
    if (!cp_tune_home(&gap_from, gap_hz, RADIO_FM))
        radio_request(gap_hz, RADIO_FM);        /* as the pages do */
    for (int i = 0; i < gap_polls; i++)
        CHECK(cp_tune_home_poll() != CPT_HOME_LOST);
    CHECK(key_up() != TXG_OK);
}

static void refused_here(void)
{
    CHECK_EQ(key_up(), TXG_CP_WAIT);
}

static void home_from_a_gap(void)
{
    struct sbx_cp_channel rx = made(MHZ(146.58), 0, RADIO_FM), a = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    struct settings me;
    int most = 0;

    rx.ch = 6;
    a.ch = 5;
    for (gap_polls = 0; gap_polls < 3; gap_polls++)
        for (gap_at = 0, gap_hit = 1; gap_hit; gap_at++) {
            gap_hit = 0;
            me = mine();
            pick_c(&rx);
            cp_tune_from(&gap_from);
            gap_hz = radio.hz;
            gap_n = -1;
            radio_request(MHZ(28.4), RADIO_CW);
            between = end_here;
            end_here();                         /* 0: before the radio's turn */
            radio_turn();
            between = 0;
            if (!gap_hit)
                break;                          /* past the turn's last gap */
            most = gap_at;
            for (int i = 0; i < 4; i++) {
                CHECK(key_up() != TXG_OK);
                home_turn();
            }
            CHECK_EQ(radio.hz, MHZ(146.58));
            CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 6);
            CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
            CHECK_EQ(on_card().hz, MHZ(146.52));
            tune(MHZ(146.52), -1);
            CHECK(tx_guard_cp_vfo());
            CHECK(all_is(&me));
            CHECK_EQ(key_up(), TXG_OK);
        }
    CHECK(most >= 8);

    /* the channel asked for again by another request meanwhile: still it */
    me = mine();
    pick_c(&rx);
    cp_tune_from(&gap_from);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(146.58), RADIO_FM), 1);
    tune(MHZ(146.58), -1);
    CHECK_EQ(key_up(), TXG_CP_WAIT);
    CHECK_EQ(home_turn(), CPT_HOME_BACK);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* the operator tunes away while it comes back: his VFO, but not before the radio is there */
    cp_tune_from(&gap_from);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(146.58), RADIO_FM), 1);
    radio_turn();
    radio_request(MHZ(146.52), RADIO_FM);
    CHECK_EQ(cp_tune_home_poll(), CPT_HOME_NONE);
    CHECK_EQ(radio.hz, MHZ(146.58));
    CHECK_EQ(key_up(), TXG_CP_WAIT);
    home_turn();
    home_turn();
    CHECK(tx_guard_cp_vfo());
    CHECK(all_is(&me));
    CHECK_EQ(key_up(), TXG_OK);
    /* a second page before the first one's way home is done */
    pick_c(&rx);
    cp_tune_from(&gap_from);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(146.58), RADIO_FM), 1);
    radio_turn();
    cp_tune_from(&gap_from);
    CHECK_EQ(gap_from.c.ch, 6);
    tune(MHZ(50.1), RADIO_CW);
    cp_tune_home_poll();
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(146.58), RADIO_FM), 1);
    home_turn();
    home_turn();
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
    /* a page that began under a pick: to the channel picked, from where the
       radio was then too */
    for (int f = 0; f < 2; f++) {
        me = mine();
        if (f)
            pick_c(&rx);                        /* from the receive-only one */
        CHECK_EQ(cp_tune(&a, 0), 0);
        gap_hz = radio.hz;
        cp_tune_from(&gap_from);
        CHECK_EQ(gap_from.c.ch, 5);
        tune(MHZ(28.4), RADIO_CW);
        CHECK_EQ(cp_tune_home(&gap_from, gap_hz, RADIO_FM), 1);
        home_turn();
        home_turn();
        CHECK_EQ(radio.hz, MHZ(146.94));
        CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 5);
        tune(MHZ(146.52), -1);
        CHECK(all_is(&me));
    }
    /* the settings held as it comes back (until the restart): refused without
       a gap, then not the channel, not to be set now, but his VFO */
    pick_c(&rx);
    cp_tune_from(&gap_from);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(146.58), RADIO_FM), 1);
    radio_turn();
    held = 1;
    on_drop = refused_here;
    CHECK_EQ(cp_tune_home_poll(), CPT_HOME_NONE);
    on_drop = 0;
    CHECK_EQ(key_up(), TXG_CP_WAIT);
    CHECK_EQ(radio.hz, MHZ(146.58));
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(146.52));
    CHECK(tx_guard_cp_vfo());
    CHECK_EQ(key_up(), TXG_OK);
    held = 0;
    /* not held: home */
    pick_c(&rx);
    cp_tune_from(&gap_from);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(146.58), RADIO_FM), 1);
    radio_turn();
    CHECK_EQ(home_turn(), CPT_HOME_BACK);
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
}

/* a width asked together with a new frequency is that frequency's, off a
 * channel too; one asked on the channel before is not */
static void width_asked(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), b = made(MHZ(146.55), MHZ(146.55), RADIO_FM);

    for (int f = 0; f < 3; f++) {
        mine();
        pick_c(&a);
        radio_request(MHZ(146.40), RADIO_FM);   /* PRESETS, CI-V: FM and its filter */
        radio_want_filter = f;
        radio_turn();
        CHECK(tx_guard_cp_vfo());
        CHECK_EQ(radio.filter, f);
        mine();
        pick_c(&a);
        radio_want_filter = f;                  /* on the channel, not taken yet; then tuned away */
        tune(MHZ(146.40), RADIO_FM);
        CHECK_EQ(radio.filter, fm_filter(&vfo));
        CHECK_EQ(radio_want_filter, -1);
        CHECK_EQ(radio_filter_before, -1);
        mine();                                 /* on the VFO: as ever */
        radio_want_filter = f;
        tune(MHZ(146.40), RADIO_FM);
        CHECK_EQ(radio.filter, f);
        mine();                                 /* a pick refused: its own width is dropped, not one asked since */
        can_set = 0;
        b.flags = SBX_CP_FLAG_NARROW;
        CHECK_EQ(cp_tune(&b, 0), 0);
        radio_turn();
        can_set = 1;
        CHECK_EQ(radio.filter, fm_filter(&vfo));
        CHECK_EQ(radio_want_filter, -1);
        CHECK_EQ(cp_tune(&b, 0), 0);
        radio_request(MHZ(146.40), RADIO_FM);
        radio_want_filter = f;
        radio_turn();
        CHECK(tx_guard_cp_vfo());
        CHECK_EQ(radio.filter, f);
    }
}

/* COLOR CODE FREE listens for the color code a key-up sends, after a
 * change by hand too */
static void sent_cc(void)
{
    struct sbx_cp_channel d = made(MHZ(441.0), MHZ(441.0), RADIO_DMR);
    struct tx_guard_cp_ch g;
    struct dv_tx_cfg t;

    d.code_a = 7;
    d.dest_kind = SBX_CP_KIND_GROUP;
    d.dest_id = 9;
    d.tx_rule = SBX_CP_RULE_CC_FREE;
    mine();
    pick_c(&d);
    CHECK_EQ(tx_guard_cp_on(&g), 1);
    CHECK_EQ(g.cc, 7);
    dv_tx_load(&t, &saved);
    t.dmr_cc = 3;
    dv_tx_store(&t, &saved);
    CHECK_EQ(key_up(), TXG_CP_NOT);             /* not taken yet */
    radio_cp_hand = 1;
    radio_turn();
    CHECK_EQ(tx_guard_cp_on(&g), 1);
    CHECK_EQ(g.cc, 3);
    CHECK_EQ(g.rule, TXG_CP_CC_FREE);
    dv_tx_lock_all();                           /* locked: what is sent is not the settings' */
    radio_cp_hand = 1;
    radio_turn();
    CHECK_EQ(tx_guard_cp_on(&g), 1);
    dv_tx_fixed(&t);
    CHECK_EQ(g.cc, t.dmr_cc);
}

/* what an app is told of the channel (launch.h LT_CP) */
static void carried(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    struct launch_cp o;

    mine();
    CHECK_EQ(cp_tune_carry(&o), 0);
    CHECK_EQ(o.hz, 0u);
    a.tx_rule = SBX_CP_RULE_FREE;
    a.flags = SBX_CP_FLAG_NARROW;
    CHECK_EQ(cp_tune(&a, 0), 0);
    CHECK_EQ(cp_tune_carry(&o), -1);            /* being set: no app now */
    radio_turn();
    duplex_set(DUP_SIMPLEX);
    CHECK_EQ(cp_tune_carry(&o), 1);
    CHECK_EQ(o.hz, MHZ(146.94));
    CHECK_EQ(o.tx_hz, MHZ(146.34));
    CHECK_EQ(o.id, tone_tx_id(&radio_tone, 1, 0));
    CHECK_EQ(o.mode, RADIO_FM);
    CHECK_EQ(o.rx_only, 0);
    CHECK_EQ(o.rule, TXG_CP_FREE);
    CHECK_EQ(o.back, RADIO_FM + 1);
    CHECK_EQ(o.around, 1);
    CHECK_EQ(o.narrow, 1);
    CHECK(o.tone_mode != 0);
    CHECK_EQ(tone_ctcss_dhz[o.tone_ctcss - 1], 1000);
    a.tx_hz = 0;
    pick_c(&a);
    CHECK_EQ(cp_tune_carry(&o), 1);
    CHECK_EQ(o.rx_only, 1);
    CHECK_EQ(o.around, 0);
    set_at(MHZ(146.52), RADIO_FM);              /* left, the settings not back yet */
    CHECK_EQ(cp_tune_carry(&o), -1);
}

/* ---- any order of things, a key-up tried at every point, the settings
 * file taken at every point. What may never be: a key-up that is neither
 * the channel's as picked (or changed by hand on it) nor his own VFO's; a
 * receive-only channel keyed; a file with a channel's values, or a
 * receive-only channel's frequency as the VFO's */
static struct {
    struct sbx_cp_channel c;            /* the last pick */
    struct settings me, on;             /* the VFO's; as the pick left them */
    uint8_t hand, again;                /* changed by hand; the last pick is of the channel it was on, in another mode by hand */
    uint32_t vfo_hz;
    int bad, keyed, waits, vfo, on_ch;
} z;

static uint32_t rnd(uint32_t n)
{
    static uint32_t x = 2463534242u;

    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    return x % n;
}

static void look(void)
{
    static const int srcs[] = { TXG_SRC_MIC, TXG_SRC_FT8, TXG_SRC_KEY, TXG_SRC_HOTSPOT, TXG_SRC_BEACON, TXG_SRC_DVREPLY };
    struct settings f = on_card();
    uint8_t a[OWN_N], b[OWN_N];
    struct tx_guard_cp_ch g;

    own_of(&f, a);
    own_of(&z.me, b);
    if (memcmp(a, b, OWN_N))
        z.bad |= 1;                     /* the file: his own, always */
    if (f.hz != z.vfo_hz)
        z.bad |= 2;
    for (unsigned i = 0; i < sizeof srcs / sizeof srcs[0]; i++) {
        uint32_t tx = 0;
        int why;

        tx_freq(srcs[i], &tx);
        why = key_src(srcs[i]);
        if (why == TXG_CP_WAIT)
            z.waits++;
        if (why != TXG_OK)
            continue;
        z.keyed++;
        if (tx_guard_cp_on(&g)) {
            struct settings now = force_of(&saved);
            const struct sbx_cp_channel *c = cp_tune_channel();
            uint8_t p[OWN_N], q[OWN_N];

            z.on_ch++;
            if (!c) {                   /* keyed on a channel the screen does not name */
                z.bad |= 64;
                continue;
            }
            if (c->ch != z.c.ch) {      /* the last pick not carried out: on the one before it */
                z.c = *c;
                z.hand = 1;
            }
            if (z.again && !can_set && radio.mode != c->mode)
                z.hand = 1;             /* the same picked again and refused: as it was by hand */
            if (g.rx_only || g.hz != z.c.rx_hz || radio.hz != z.c.rx_hz)
                z.bad |= 4;
            if (tx != z.c.tx_hz && !(duplex_by_hand() && tx == z.c.rx_hz))
                z.bad |= 8;
            own_of(&now, p);
            own_of(&z.on, q);
            if (!z.hand && (memcmp(p, q, OWN_N) || radio.mode != z.c.mode))
                z.bad |= 16;
        } else {
            z.vfo++;
            if (!all_is(&z.me) || (cur.ch && cp_tune_channel()))
                z.bad |= 32;
        }
    }
}

static void any_order(void)
{
    static const uint32_t place[] = { MHZ(146.52), MHZ(146.94), MHZ(146.58), MHZ(441.0), MHZ(145.61), 14200000 };
    struct sbx_cp_channel pool[6];
    int back = 0, lost = 0;

    pool[0] = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    pool[1] = made(MHZ(146.58), 0, RADIO_FM);
    pool[2] = made(MHZ(441.0), MHZ(441.0), RADIO_DMR);
    pool[2].code_a = 7;
    pool[2].dest_kind = SBX_CP_KIND_GROUP;
    pool[2].dest_id = 9;
    pool[3] = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    pool[4] = made(14200000, 14210000, RADIO_USB);
    pool[5] = made(MHZ(146.94), MHZ(146.94), RADIO_FM);
    pool[5].flags = SBX_CP_FLAG_NARROW;
    for (int i = 0; i < 6; i++)
        pool[i].ch = (uint16_t)(20 + i);
    memset(&z, 0, sizeof z);
    z.me = mine();
    z.vfo_hz = saved.hz;
    between = look;
    for (int k = 0; k < 60000 && !z.bad; k++) {
        int op = (int)rnd(16);

        if (op < 4) {
            struct sbx_cp_channel c = pool[rnd(6)];
            int from_vfo = !vfo_on, again = cp_tune_channel() && cp_tune_channel()->ch == c.ch && radio.mode != c.mode;

            if (from_vfo && tx_guard_cp_vfo() && !home.have)
                saved.hz = radio.hz;            /* main.c put_dials: his VFO's, saved */
            if (from_vfo && tx_guard_cp_vfo() && !home.have)
                z.vfo_hz = radio.hz;
            if (!cp_tune(&c, 0)) {
                z.c = c;
                z.on = force_of(&saved);
                z.on.vs_filter[RADIO_FM] = saved.vs_filter[RADIO_FM];
                z.hand = 0;
                z.again = (uint8_t)again;
            }
        } else if (op < 8) {
            radio_request(place[rnd(6)] + (rnd(3) ? 0 : 10), rnd(3) ? -1 : (int)(rnd(2) ? RADIO_FM : RADIO_DV));
        } else if (op == 8 && cp_tune_channel()) {      /* a tone by hand */
            struct tone_cfg t = radio_tone;

            t.ctcss = (int)rnd(20);
            t.mode = (int)rnd(TONE_MODES);
            radio_tone = t;
            tone_cfg_store(&t, &saved.tone_mode, &saved.tone_ctcss, &saved.tone_dcs, &saved.tone_dcs_inv);
            radio_cp_hand = 1;
            z.hand = 1;
        } else if (op == 9 && cp_tune_channel()) {
            duplex_set(DUP_SIMPLEX);
            z.hand = 1;
        } else if (op == 10 && cp_tune_channel() && radio_want_seq == done) {   /* asked after a request: that one's (width_asked) */
            radio_want_filter = (int)rnd(3);
            radio_cp_hand = 1;
            z.hand = 1;
        } else if (op == 11) {
            can_set = rnd(4) != 0;
        } else if (op == 12 && rnd(8) == 0) {           /* the power off here, and on again */
            struct settings f = on_card();

            start_with(&f);
            for (int m = 0; m < DVTX_N; m++)
                dv_tx_unlock(m, 1, 1);
            for (int i = 0; i < 4; i++)
                plug[i] = pool[i];
            if (rnd(4) == 0)
                memset(plug, 0, sizeof plug);
            z.hand = 1;                 /* what the pick will leave: not looked at until the next */
            if (cp_tune_homing())
                z.c = pool[cp_tune_homing() - 20];
        } else if (op == 13) {
            int r = cp_tune_home_poll();

            back += r == CPT_HOME_BACK;
            lost += r == CPT_HOME_LOST;
        } else {
            look();
            radio_turn();
        }
        if (cp_tune_channel() && radio.mode != z.c.mode)
            z.hand = 1;
        look();
    }
    between = 0;
    can_set = 1;
    CHECK_EQ(z.bad, 0);
    CHECK(z.keyed > 1000 && z.waits > 1000 && z.vfo > 1000 && z.on_ch > 1000);
    CHECK(back > 20 && lost > 5);
}

/* any order again, with the pages: a route of their own with a frequency
 * (cp_tune_leave), the radio borrowed and given back, keyed at times. A
 * receive-only channel's frequency (146.580) is one nobody tunes by hand
 * here: so never a key-up there */
static void look_page(void)
{
    static const int srcs[] = { TXG_SRC_MIC, TXG_SRC_VOX, TXG_SRC_WEB, TXG_SRC_BEACON, TXG_SRC_HOTSPOT, TXG_SRC_FT8 };
    struct tx_guard_cp_ch g;

    if (on_card().hz == MHZ(146.58) || on_card().tone_ctcss != z.me.tone_ctcss)
        z.bad |= 1;
    for (unsigned i = 0; i < sizeof srcs / sizeof srcs[0]; i++) {
        uint32_t tx = 0;

        tx_freq(srcs[i], &tx);
        if (key_src(srcs[i]) != TXG_OK) {
            z.waits++;
            continue;
        }
        z.keyed++;
        if (radio.hz == MHZ(146.58) || tx == MHZ(146.58))
            z.bad |= 2;
        if (tx_guard_cp_on(&g)) {
            z.on_ch++;
            if (g.rx_only || radio.hz != g.hz || !cp_tune_channel())
                z.bad |= 4;
            if (tx != g.tx_hz && !(duplex_by_hand() && tx == g.hz))
                z.bad |= 8;
            if (radio.mode == RADIO_FM && id_now(srcs[i]) != g.id)
                z.bad |= 16;
        } else {
            z.vfo++;
            if (!tx_guard_cp_vfo() || vfo_on)   /* the settings are a channel's still */
                z.bad |= 32;
            if (radio_tone.ctcss != z.me.tone_ctcss - 1 || radio_tone.mode != TONE_TSQL)
                z.bad |= 64;
        }
    }
}

static void any_page(void)
{
    static const uint32_t place[] = { MHZ(146.52), MHZ(146.94), MHZ(441.0), MHZ(145.61), 14200000 };
    struct sbx_cp_channel pool[6];
    struct cp_tune_way way[2];                  /* two pages that borrow it, each on its own */
    int from[2] = { 0, 0 }, both = 0, borrow = 0, back = 0, refused = 0, own_routes = 0;

    pool[0] = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    pool[1] = made(MHZ(146.58), 0, RADIO_FM);
    pool[2] = made(MHZ(441.0), MHZ(441.0), RADIO_DMR);
    pool[2].code_a = 7;
    pool[2].dest_kind = SBX_CP_KIND_GROUP;
    pool[2].dest_id = 9;
    pool[3] = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    pool[4] = made(14200000, 14210000, RADIO_USB);
    pool[5] = made(MHZ(146.58), 0, RADIO_DV);
    for (int i = 0; i < 6; i++)
        pool[i].ch = (uint16_t)(20 + i);
    memset(&z, 0, sizeof z);
    z.me = mine();
    between = look_page;
    for (int k = 0; k < 120000 && !z.bad; k++) {
        int op = (int)rnd(18);

        if (op < 4) {
            cp_tune(&pool[rnd(6)], 0);
        } else if (op < 6) {
            radio_request(place[rnd(5)] + (rnd(3) ? 0 : 10), rnd(3) ? -1 : (int)(rnd(2) ? RADIO_FM : RADIO_DV));
        } else if (op == 6) {                   /* DR, DV MEMORY */
            uint32_t hz = place[rnd(5)];
            char ur[9];

            format(ur, sizeof ur, "Q1P%05d", (int)rnd(99999));
            radio_tx.on = rnd(4) == 0;
            if (!cp_tune_leave(hz, RADIO_DV)) {
                int on = tx_guard_cp_on(&(struct tx_guard_cp_ch){ 0 });

                memcpy(saved.dv_ur, ur, 8);
                radio_cp_hand = 1;
                radio_tx.on = 0;
                radio_request(hz, RADIO_DV);
                between = 0;
                can_set = 1;
                for (int i = 0; i < 3; i++)
                    home_turn();
                between = look_page;
                if (memcmp(saved.dv_ur, ur, 8))
                    z.bad |= 256;               /* its route lost: the operator would call elsewhere */
                own_routes += !on;
            } else {
                refused++;
            }
            radio_tx.on = 0;
        } else if (op == 7) {
            int k2 = (int)rnd(2);

            if (!from[k2]) {
                cp_tune_from(&way[k2]);
                from[k2] = 1;
                both += from[!k2];
                borrow += way[k2].c.ch != 0;
                radio_request(place[rnd(5)], RADIO_CW);
            }
        } else if (op == 8) {
            int k2 = (int)rnd(2);

            if (from[k2] && !cp_tune_home(&way[k2], way[k2].hz, way[k2].mode)) {
                if (way[k2].hz == MHZ(146.58))
                    z.bad |= 512;
                radio_request(way[k2].hz, way[k2].mode);
            }
            from[k2] = 0;
        } else if (op == 9) {
            can_set = rnd(4) != 0;
        } else if (op == 10 && cp_tune_channel()) {
            radio_want_filter = (int)rnd(3);
            radio_cp_hand = 1;
        } else if (op == 11 && cp_tune_channel()) {
            duplex_set(DUP_SIMPLEX);
        } else if (op == 12) {
            back += cp_tune_home_poll() == CPT_HOME_BACK;
        } else {
            radio_turn();
        }
        look_page();
    }
    between = 0;
    can_set = 1;
    CHECK_EQ(z.bad, 0);
    CHECK(z.keyed > 1000 && z.waits > 1000 && z.vfo > 1000 && z.on_ch > 1000);
    CHECK(borrow > 500 && both > 500 && back > 200 && refused > 500 && own_routes > 500);
}

/* a retune the radio refuses, just as a page ends: it is let go of nowhere
 * but where it was before, or on a channel by its rules, and never for good */
static struct cp_tune_way mid_way;
static int mid_n;
static void mid_home(void)
{
    if (radio.hz == MHZ(146.58) && !mid_n++)
        CHECK_EQ(cp_tune_home(&mid_way, mid_way.c.rx_hz, RADIO_FM), 1);
    CHECK(key_up() != TXG_OK);
}

static void settled(int why)
{
    CHECK_EQ(key_up(), why);
    CHECK(tx_guard_cp_vfo() || (cp_tune_channel() != 0 && vfo_on));    /* the channel's settings in too, not its rules alone */
    CHECK_EQ(tx_guard_cp_vfo() && vfo_on, 0);
    CHECK(!cp_tune_homing());
}

/* a page begins in the instant a request was refused, before left() */
static void mid_from(void)
{
    if (!mid_n && tx_guard_cp_failed()) {
        cp_tune_from(&mid_way);
        mid_n = 1;
    }
}

/* the same, what it begins on being a receive-only channel still held: it
 * ends there again, by that channel's rules. @how 0: DR's leaving refused,
 * then a pick too; 1: a way home let go, refused, on its frequency already;
 * 2: a way home refused, then let go, refused, on another channel */
static void refused_begins(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.58), 0, RADIO_FM);
    static struct cp_tune_way first;

    a.ch = 5;
    rx.ch = 6;
    for (int how = 0; how < 3; how++) {
        struct settings me = mine();

        pick_c(how == 2 ? &a : &rx);
        if (how == 0) {
            CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
            can_set = 0;
            tune(MHZ(145.61), RADIO_DV);
            CHECK_EQ(cp_tune(&a, 0), 0);
        } else {
            cp_tune_from(&first);
            if (how == 1)
                tune(MHZ(28.4), RADIO_CW);
            else
                pick_c(&rx);
            can_set = how == 1;
            CHECK_EQ(cp_tune_home(&first, first.hz, first.mode), 1);
            radio_turn();
            can_set = 0;
            radio_request(MHZ(146.52), RADIO_FM);
            cp_tune_home_poll();
        }
        CHECK_EQ(radio.hz, MHZ(146.58));
        mid_n = 0;
        between = mid_from;
        radio_turn();
        between = 0;
        CHECK_EQ(mid_n, 1);
        can_set = 1;
        tune(MHZ(28.4), RADIO_CW);
        for (int i = 0; i < 3; i++)             /* there: off every channel */
            home_turn();
        CHECK(tx_guard_cp_vfo());
        CHECK(!cp_tune_homing());
        if (!cp_tune_home(&mid_way, mid_way.hz, mid_way.mode))
            radio_request(mid_way.hz, mid_way.mode);
        for (int i = 0; i < 6; i++) {
            home_turn();
            CHECK(key_up() != TXG_OK);
        }
        CHECK_EQ(radio.hz, MHZ(146.58));
        settled(TXG_CP_RX_ONLY);
        CHECK_EQ(on_card().hz, MHZ(146.52));
        tune(MHZ(146.52), -1);
        CHECK(tx_guard_cp_vfo());
        CHECK(all_is(&me));
    }

    /* a start's channel, not read yet as a page begins, and let go while the
       page had the radio: read from the card as it ends, all of it */
    struct settings s = mine();

    s.cp_ch = 5;
    s.cp_crc = cp_tune_crc(&a);
    plug[0] = a;
    saved = s;
    plug_state = CPL_BUSY;
    cp_tune_load(&s, 0);
    home_turn();
    memset(&mid_way, 0, sizeof mid_way);
    cp_tune_from(&mid_way);
    CHECK_EQ(mid_way.unread, 1);
    tune(MHZ(28.4), RADIO_CW);
    for (int i = 0; i < 3; i++)
        home_turn();
    CHECK(tx_guard_cp_vfo());
    CHECK(!cp_tune_homing());
    CHECK_EQ(cp_tune_home(&mid_way, mid_way.hz, mid_way.mode), 1);
    for (int i = 0; i < 3; i++) {
        home_turn();
        CHECK_EQ(key_up(), TXG_CP_WAIT);        /* not read yet */
    }
    plug_state = CPL_DONE;
    for (int i = 0; i < 4; i++)
        home_turn();
    CHECK_EQ(radio.hz, MHZ(146.94));
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->tx_hz : 0, MHZ(146.34));
    settled(TXG_OK);
}

static void refused_retunes(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.58), 0, RADIO_FM);
    struct settings me;

    a.ch = 5;
    rx.ch = 6;
    power_on();
    /* 1: on the receive-only channel, its rules not in force yet, as a page
       ends that began on another; the operator tunes, refused */
    mine();
    pick_c(&a);
    cp_tune_from(&mid_way);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune(&rx, 0), 0);
    mid_n = 0;
    between = mid_home;
    radio_turn();
    between = 0;
    CHECK_EQ(mid_n > 0, 1);
    can_set = 0;
    radio_request(MHZ(146.52), RADIO_FM);
    for (int i = 0; i < 6; i++) {
        home_turn();
        CHECK(key_up() != TXG_OK);
    }
    can_set = 1;
    settled(TXG_CP_RX_ONLY);

    /* 2: a page leaves the receive-only channel, refused; another borrows
       the radio, before or after the next turn, and ends */
    for (int late = 0; late < 2; late++) {
        me = mine();
        pick_c(&rx);
        CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
        can_set = 0;
        tune(MHZ(145.61), RADIO_DV);
        CHECK_EQ(radio.hz, MHZ(146.58));
        can_set = 1;
        CHECK_EQ(cp_tune_leave(MHZ(145.25), RADIO_DV), -3);     /* nor set anything before it is settled */
        CHECK_EQ(cp_tune_stay(), -3);
        if (late)
            home_turn();
        cp_tune_from(&mid_way);
        tune(MHZ(28.4), RADIO_CW);
        if (!cp_tune_home(&mid_way, mid_way.hz, mid_way.mode))
            radio_request(mid_way.hz, mid_way.mode);
        for (int i = 0; i < 4; i++) {
            home_turn();
            CHECK(key_up() != TXG_OK || radio.hz != MHZ(146.58));
        }
        CHECK_EQ(radio.hz, MHZ(146.58));
        settled(TXG_CP_RX_ONLY);
        tune(MHZ(146.52), -1);
        CHECK(all_is(&me));
    }
    /* nobody borrows it: on the channel again, all of it, by itself */
    me = mine();
    pick_c(&a);
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
    can_set = 0;
    tune(MHZ(145.61), RADIO_DV);
    for (int i = 0; i < 3; i++)
        home_turn();
    can_set = 1;
    settled(TXG_OK);
    CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 5);
    CHECK_EQ(on_card().hz, MHZ(146.52));
    tune(MHZ(146.52), -1);
    CHECK(all_is(&me));

    /* 4: DR leaves a start's channel, not read from the card yet, and
       another page begins before the next turn: to a frequency there is */
    for (int go = 0; go < 2; go++) {
        struct settings s = mine();

        s.cp_ch = 6;
        s.cp_crc = cp_tune_crc(&rx);
        plug[0] = rx;
        saved = s;
        plug_state = CPL_BUSY;
        cp_tune_load(&s, 0);
        CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
        if (go)
            radio_request(MHZ(145.61), RADIO_DV);
        cp_tune_from(&mid_way);
        tune(MHZ(28.4), RADIO_CW);
        plug_state = CPL_DONE;
        if (!cp_tune_home(&mid_way, mid_way.hz, mid_way.mode))
            radio_request(mid_way.hz, mid_way.mode);
        CHECK(radio_want_hz != 0);
        for (int i = 0; i < 4; i++)
            home_turn();
        CHECK_EQ(radio.hz, go ? MHZ(145.61) : MHZ(146.52));     /* where he went, or was */
        CHECK(tx_guard_cp_vfo());
        CHECK(!cp_tune_homing());
    }

    /* 5: a settings copy loaded while a page has the radio: no channel can
       be set until the restart, so the VFO, by itself */
    for (int how = 0; how < 4; how++) {
        me = mine();
        if (how == 2) {                         /* the VFO on the channel's own frequency */
            tune(MHZ(146.58), -1);
            me = saved;
        }
        pick_c(&rx);
        cp_tune_from(&mid_way);
        tune(MHZ(28.4), RADIO_CW);
        held = 1;
        CHECK_EQ(cp_tune_home(&mid_way, mid_way.hz, mid_way.mode), 1);
        if (how == 1) {                         /* there already, and refused to leave */
            radio_turn();
            can_set = 0;
            for (int i = 0; i < 3; i++) {
                home_turn();
                CHECK_EQ(key_up(), TXG_CP_WAIT);
            }
            can_set = 1;
        }
        for (int i = 0; i < 6; i++)
            home_turn();
        CHECK_EQ(radio.hz, how == 2 ? MHZ(146.58) : MHZ(146.52));
        CHECK_EQ(radio.mode, RADIO_FM);
        CHECK(tx_guard_cp_vfo());
        settled(TXG_OK);
        CHECK_EQ(radio_tone.ctcss, me.tone_ctcss - 1);
        held = 0;
    }
}

/* a start's channel not read yet as page 1 began; a receive-only channel
 * picked meanwhile; page 1 ends, and before the radio has moved off that
 * channel page 2 begins. It ends there by that channel's rules, never as the
 * VFO. @how 0: the way home and the dial both refused, page 2 between the
 * refusal and left(); 1: the same, page 2 right after the poll that let the
 * way home go; 2: nothing refused, the channel's frequency asked for again
 * before the radio's turn */
static void unread_then_picked(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.58), 0, RADIO_FM);
    static struct cp_tune_way first;

    a.ch = 5;
    rx.ch = 6;
    for (int how = 0; how < 3; how++) {
        struct settings s = mine();

        s.cp_ch = 5;
        s.cp_crc = cp_tune_crc(&a);
        plug[0] = a;
        saved = s;
        plug_state = CPL_BUSY;
        cp_tune_load(&s, 0);
        home_turn();
        memset(&first, 0, sizeof first);
        memset(&mid_way, 0, sizeof mid_way);
        cp_tune_from(&first);
        tune(MHZ(28.4), RADIO_CW);
        for (int i = 0; i < 3; i++)
            home_turn();
        CHECK_EQ(first.unread, 1);
        pick_c(&rx);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        can_set = how == 2;
        CHECK_EQ(cp_tune_home(&first, first.hz, first.mode), 1);
        if (how != 2)
            radio_turn();
        radio_request(how == 2 ? MHZ(146.58) : MHZ(147.5), RADIO_FM);
        mid_n = 0;
        if (how == 0) {
            cp_tune_home_poll();
            between = mid_from;
            radio_turn();
            between = 0;
            CHECK_EQ(mid_n, 1);
        } else {
            if (how == 1)
                radio_turn();
            cp_tune_home_poll();
            cp_tune_from(&mid_way);
        }
        CHECK_EQ(mid_way.c.ch, 6);
        can_set = 1;
        tune(MHZ(28.4), RADIO_CW);
        for (int i = 0; i < 3; i++)
            home_turn();
        if (!cp_tune_home(&mid_way, mid_way.hz, mid_way.mode))
            radio_request(mid_way.hz, mid_way.mode);
        for (int i = 0; i < 6; i++) {
            home_turn();
            CHECK(key_up() != TXG_OK);
        }
        CHECK_EQ(radio.hz, MHZ(146.58));
        settled(TXG_CP_RX_ONLY);
        CHECK(on_card().hz != MHZ(146.58));
        plug_state = CPL_DONE;
        tune(MHZ(146.52), -1);
        CHECK(tx_guard_cp_vfo());
    }
}

/* DR's retune off a channel refused, the VFO on that channel's frequency
 * under it, and a settings copy loaded: no channel can be set, nor is there
 * another frequency to go to. The channel's rules stay, nothing is asked
 * over and over, and he, or a page, tunes away as ever */
static void held_on_its_frequency(void)
{
    struct sbx_cp_channel rx = made(MHZ(146.58), 0, RADIO_FM);

    rx.ch = 6;
    for (int how = 0; how < 3; how++) {
        mine();
        tune(MHZ(146.58), -1);
        pick_c(&rx);
        CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
        can_set = 0;
        tune(MHZ(145.61), RADIO_DV);
        can_set = 1;
        if (how == 2) {                 /* no copy loaded: on the channel again, all of it */
            for (int i = 0; i < 3; i++)
                home_turn();
            CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 6);
            settled(TXG_CP_RX_ONLY);
            tune(MHZ(146.52), -1);
            break;
        }
        held = 1;
        requests = 0;
        for (int i = 0; i < 100; i++) {
            home_turn();
            CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        }
        CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 6);     /* shown, whose rules they are */
        CHECK(requests <= 3);
        CHECK(!cp_tune_homing());
        CHECK(!tx_guard_cp_waiting());
        if (how) {
            CHECK_EQ(cp_tune_leave(MHZ(146.52), RADIO_FM), 0);
            tune(MHZ(146.52), RADIO_FM);
        } else {
            tune(MHZ(146.52), -1);
        }
        home_turn();
        CHECK(tx_guard_cp_vfo());
        settled(TXG_OK);
        held = 0;
    }
    /* his VFO elsewhere: there, by itself */
    mine();
    pick_c(&rx);
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
    can_set = 0;
    tune(MHZ(145.61), RADIO_DV);
    can_set = 1;
    held = 1;
    for (int i = 0; i < 6; i++)
        home_turn();
    CHECK_EQ(radio.hz, MHZ(146.52));
    CHECK(tx_guard_cp_vfo());
    settled(TXG_OK);
    held = 0;
}

/* a mode the radio refuses, on the frequency it is on, and the dial turned
 * while it was being set: the dial's request is carried out, not written
 * over by what the radio was on */
static int late_n;
static void late_dial(void)
{
    if (!late_n++)
        radio_request(MHZ(146.52), RADIO_FM);
}

static void refused_then_dialled(void)
{
    struct sbx_cp_channel rx = made(MHZ(145.61), 0, RADIO_FM), dv = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");

    rx.ch = 6;
    dv.ch = 7;
    mine();
    pick_c(&rx);
    CHECK_EQ(cp_tune(&dv, 0), 0);
    can_set = late_n = 0;
    between = late_dial;
    radio_turn();
    between = 0;
    CHECK(late_n > 0);
    CHECK_EQ(radio_want_hz, MHZ(146.52));
    CHECK(key_up() != TXG_OK);          /* FM, on a D-STAR channel */
    can_set = 1;
    for (int i = 0; i < 3; i++)
        home_turn();
    CHECK_EQ(radio.hz, MHZ(146.52));
    CHECK(tx_guard_cp_vfo());
    settled(TXG_OK);
}

/* a page ends inside left(), as the radio leaves channel X: its way home, to
 * another channel, waits from then on. X's rules go with X all the same: he
 * tunes to X's very frequency, and is on his VFO there. X sends without a
 * tone or a code, so nothing else would refuse it: on X's TX frequency */
static struct cp_tune_way in_way;
static int in_n;
static void in_home(void)
{
    if (in_left && !vfo_on && !in_n) {
        in_n = 1;
        cp_tune_home(&in_way, in_way.hz, in_way.mode);
    }
}

static void left_for_good(void)
{
    struct sbx_cp_channel w = made(MHZ(146.58), 0, RADIO_FM), x = made(14200000, 14210000, RADIO_USB);

    w.ch = 9;
    x.ch = 8;
    for (int usb = 0; usb < 2; usb++) {
        struct settings me = mine();

        if (!usb) {
            x = made(MHZ(146.94), MHZ(146.34), RADIO_FM);
            x.ch = 8;
        } else {
            x = made(14200000, 14210000, RADIO_USB);
            x.ch = 8;
        }
        pick_c(&w);
        cp_tune_from(&in_way);
        pick_c(&x);
        in_n = 0;
        between = in_home;
        radio_request(MHZ(28.4), -1);
        radio_turn();
        between = 0;
        CHECK_EQ(in_n, 1);
        radio_request(x.rx_hz, x.mode);
        for (int i = 0; i < 6; i++) {
            struct tx_guard_cp_ch g;

            home_turn();
            CHECK(!tx_guard_cp_on(&g));
        }
        CHECK_EQ(radio.hz, x.rx_hz);
        CHECK(tx_guard_cp_vfo());
        CHECK_EQ(radio_tone.ctcss, me.tone_ctcss - 1);
        CHECK(!cp_tune_homing());
    }
}

/* a page's way home, to a start's channel not read yet, begun as the radio
 * leaves channel X and given up before X is let go: X's settings still go */
static void in_home_lost(void)
{
    if (!in_left)
        return;
    if (++in_n == 1) {
        cp_tune_home(&in_way, in_way.hz, in_way.mode);
    } else if (in_n == 2) {
        plug_state = CPL_DONE;          /* read, and not there any more */
        cp_tune_home_poll();
    }
}

static void left_settings_too(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), x = fm_tone(MHZ(146.76), MHZ(146.16), 1273);
    struct settings me = mine(), s = me;

    a.ch = 5;
    x.ch = 6;
    s.cp_ch = 5;
    s.cp_crc = cp_tune_crc(&a);
    memset(plug, 0, sizeof plug);
    saved = s;
    plug_state = CPL_BUSY;
    cp_tune_load(&s, 0);
    home_turn();
    memset(&in_way, 0, sizeof in_way);
    cp_tune_from(&in_way);
    CHECK_EQ(in_way.unread, 1);
    tune(MHZ(28.4), RADIO_CW);
    for (int i = 0; i < 3; i++)
        home_turn();
    pick_c(&x);
    in_n = 0;
    between = in_home_lost;
    radio_request(MHZ(147.5), RADIO_FM);
    radio_turn();
    between = 0;
    CHECK(in_n >= 2);
    for (int i = 0; i < 4; i++)
        home_turn();
    CHECK(tx_guard_cp_vfo());
    CHECK_EQ(vfo_on, 0);
    CHECK_EQ(radio_tone.ctcss, me.tone_ctcss - 1);      /* his, not X's 127.3 */
    CHECK_EQ(cp_tune_stay(), 0);
    CHECK_EQ(cp_tune_leave(MHZ(146.52), RADIO_FM), 0);
    tune(MHZ(146.52), -1);
    CHECK(all_is(&me));
}

/* up to five borrowers, picks, the operator's dial, DR's leaving, retunes
 * refused at random, a copy loaded, all of it at any moment of the radio's
 * turn too, on channels some of which share a frequency. A channel's
 * frequency is keyed by that channel's rules only, but where he dialled it
 * himself (every other round), and it always comes to rest: his VFO or a
 * channel */
#define POOL5 9
static struct {
    struct sbx_cp_channel pool[POOL5];
    struct cp_tune_way way[5];
    uint32_t dialled[80];
    int dials, n_dialled, dialled_all, swaps;
    int from[5];
    int depth, bad, five, refused, keyed, on_ch, held_rounds, homes;
    struct settings me;
} b5;

static int dialled5(uint32_t hz)
{
    for (int i = 0; i < b5.n_dialled; i++)
        if (b5.dialled[i] == hz)
            return 1;
    return 0;
}

static uint32_t place5(void)
{
    static const uint32_t place[] = { MHZ(146.52), MHZ(147.5), MHZ(442.0), MHZ(50.2), 14250000 };

    if (b5.dials && b5.n_dialled < 80 && rnd(4) == 0) {
        b5.dialled_all++;
        return b5.dialled[b5.n_dialled++] = b5.pool[rnd(POOL5)].rx_hz;
    }
    return place[rnd(5)];
}

/* the channel in force is the one the guard holds, all of it */
static int by_its_rules(const struct tx_guard_cp_ch *g, uint32_t tx)
{
    const struct sbx_cp_channel *c = cp_tune_channel(), *p = 0;     /* none: he is not shown whose rules they are */

    for (int k = 0; c && k < POOL5; k++)
        if (b5.pool[k].ch == c->ch)
            p = &b5.pool[k];
    if (!p || !p->tx_hz || g->rx_only || radio.hz != g->hz || p->rx_hz != g->hz || tx != p->tx_hz)
        return 0;
    if (dialled5(radio.hz))             /* he may have asked for another mode on it, by hand */
        return 1;
    return radio.mode == p->mode && (p->mode != RADIO_FM || !p->tx_sq_kind ||
           (radio_tone.mode == TONE_TONE && tone_ctcss_dhz[radio_tone.ctcss] == p->tx_sq_value));
}

static void look5(void)
{
    static const int srcs[] = { TXG_SRC_MIC, TXG_SRC_WEB, TXG_SRC_BEACON };
    struct tx_guard_cp_ch g;
    struct settings card = on_card();

    for (int k = 0; k < POOL5; k++)
        if (card.hz == b5.pool[k].rx_hz && !dialled5(card.hz))
            b5.bad |= 8;                /* a start would have it as the VFO */

    for (unsigned i = 0; i < sizeof srcs / sizeof srcs[0]; i++) {
        uint32_t tx = 0;
        int of_channel = 0;

        tx_freq(srcs[i], &tx);
        if (key_src(srcs[i]) != TXG_OK)
            continue;
        b5.keyed++;
        for (int k = 0; k < POOL5; k++)
            of_channel |= radio.hz == b5.pool[k].rx_hz || tx == b5.pool[k].rx_hz;
        if (tx_guard_cp_on(&g)) {
            b5.on_ch++;
            if (tx != g.tx_hz || !by_its_rules(&g, tx))
                b5.bad |= 2;
        } else if (of_channel && !dialled5(radio.hz)) {
            b5.bad |= 1;                /* a channel's frequency as the VFO */
        } else if (vfo_on || radio_tone.ctcss != b5.me.tone_ctcss - 1) {
            b5.bad |= 4;                /* the VFO with a channel's settings */
        }
    }
}

static void op5(int gui)
{
    int op = (int)rnd(16), k = (int)rnd(5), n = 0;

    (void)gui;
    if (op < 3) {
        cp_tune(&b5.pool[rnd(POOL5)], 0);
    } else if (op < 5) {
        radio_request(place5(), rnd(2) ? -1 : RADIO_FM);
    } else if (op == 5) {
        uint32_t hz = place5();

        if (!cp_tune_leave(hz, RADIO_FM))
            radio_request(hz, RADIO_FM);
    } else if (op < 9) {
        if (!b5.from[k]) {
            cp_tune_from(&b5.way[k]);
            b5.from[k] = 1;
            radio_request(place5(), RADIO_CW);
        }
        for (int i = 0; i < 5; i++)
            n += b5.from[i];
        b5.five += n == 5;
    } else if (op < 12) {
        if (b5.from[k] && !cp_tune_home(&b5.way[k], b5.way[k].hz, b5.way[k].mode))
            radio_request(b5.way[k].hz, b5.way[k].mode);
        b5.homes += b5.from[k];
        b5.from[k] = 0;
    } else if (op == 12) {
        can_set = rnd(3) != 0;
        b5.refused += !can_set;
    } else {
        if (rnd(12) == 0) {             /* another code plug: the channel changed, gone, or not read again yet */
            b5.swaps++;
            plug_state = rnd(2) ? CPL_DONE : CPL_BUSY;
            if (rnd(3) == 0)
                plug[0].tx_hz ^= 1000;
            else if (rnd(4) == 0)
                plug[0].ch = 0;
        }
        cp_tune_home_poll();
    }
}

static void gap5(void)
{
    if (b5.depth)
        return;
    b5.depth = 1;
    look5();
    if (rnd(6) == 0)
        op5(1);
    look5();
    b5.depth = 0;
}

static void five_borrowers(void)
{
    int rest = 0;

    memset(&b5, 0, sizeof b5);
    b5.pool[0] = fm_tone(MHZ(146.94), MHZ(146.34), 1000);
    b5.pool[1] = made(MHZ(146.58), 0, RADIO_FM);
    b5.pool[2] = made(MHZ(441.0), MHZ(441.0), RADIO_DMR);
    b5.pool[2].code_a = 7;
    b5.pool[2].dest_kind = SBX_CP_KIND_GROUP;
    b5.pool[2].dest_id = 9;
    b5.pool[3] = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    b5.pool[4] = made(14200000, 14210000, RADIO_USB);
    b5.pool[5] = made(MHZ(145.25), 0, RADIO_DV);
    b5.pool[6] = made(MHZ(146.94), 0, RADIO_FM);        /* on another's frequency, with other rules */
    b5.pool[7] = fm_tone(MHZ(146.94), MHZ(146.94), 1273);
    b5.pool[8] = made(MHZ(145.61), 0, RADIO_FM);
    for (int i = 0; i < POOL5; i++)
        b5.pool[i].ch = (uint16_t)(20 + i);
    for (int round = 0; round < 12000 && !b5.bad && !rest; round++) {
        int hold = rnd(6) == 0 ? (int)rnd(40) : -1, n = 10 + (int)rnd(60), start = rnd(5) == 0, quiet = rnd(3) == 0;
        struct settings s = mine();

        b5.me = s;
        b5.dials = round & 1;
        b5.n_dialled = 0;
        memset(b5.from, 0, sizeof b5.from);
        if (start) {                    /* a start on a channel, not read yet */
            const struct sbx_cp_channel *c = &b5.pool[rnd(3) ? rnd(2) : 6];

            s.cp_ch = c->ch;
            s.cp_crc = cp_tune_crc(c);
            plug[0] = *c;
            saved = s;
            plug_state = CPL_BUSY;
            cp_tune_load(&s, 0);
        }
        for (int i = 0; i < n && !b5.bad; i++) {
            if (i == hold) {
                held = 1;               /* until the restart */
                b5.held_rounds++;
            }
            if (i == 8)
                plug_state = CPL_DONE;
            if (rnd(3) == 0) {
                op5(0);
            } else {
                between = gap5;
                radio_turn();
                between = 0;
            }
            look5();
        }
        plug_state = CPL_DONE;
        can_set = !quiet || held;       /* refused for good: at rest too, where the radio is */
        for (int i = 0; i < 12; i++) {
            home_turn();
            look5();
        }
        rest |= tx_guard_cp_waiting() || cp_tune_homing() || (!tx_guard_cp_vfo() && !cp_tune_channel());
        rest |= tx_guard_cp_vfo() && vfo_on ? 2 : 0;
        rest |= !tx_guard_cp_vfo() && !vfo_on && !(held && vfo.hz == radio.hz) ? 4 : 0;    /* a channel's rules alone:
                                           only with a copy loaded and his VFO there */
        if (rest || b5.bad)
            CHECK_EQ(round, -1);
        held = 0;
        can_set = 1;
        for (int i = 0; i < 4; i++)
            home_turn();
    }
    CHECK_EQ(b5.bad, 0);
    CHECK_EQ(rest, 0);
    CHECK(b5.five > 100 && b5.refused > 1000 && b5.held_rounds > 500 && b5.keyed > 10000 && b5.on_ch > 1000 && b5.homes > 5000 && b5.dialled_all > 5000 && b5.swaps > 1000);
}

/* tx_guard alone, each refusal asked by itself: a channel put, the dial
 * moved under it, a key-up with one thing not the channel's */
static void guard_alone(void)
{
    struct tx_guard_cp_ch c = { .hz = 146940000, .tx_hz = 146340000, .id = 0x1234, .mode = RADIO_FM }, b = c;

    power_on();
    tx_guard_cp_put(&c);
    tx_guard_set_dial(c.hz);
    tx_guard_cp_around(0);
    tx_guard_cp_sends(c.id);
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_FM, 0), TXG_OK);
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_USB, 0), TXG_CP_NOT);       /* another mode, not taken as the channel's yet */
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_CP_NOT);
    tx_guard_set_dial(c.hz + 5000);     /* the radio away, the operator's settings not back */
    CHECK_EQ(tx_guard_cp_why(c.hz + 5000, RADIO_FM, 0), TXG_CP_WAIT);
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_FM, 0), TXG_CP_WAIT);
    CHECK(tx_guard_cp_away());
    tx_guard_cp_left();                 /* they are */
    CHECK_EQ(tx_guard_cp_why(c.hz + 5000, RADIO_FM, 0), TXG_OK);
    CHECK(tx_guard_cp_vfo());

    c.id = TXG_CP_ID_NONE;              /* codes not known: never the same as not known */
    tx_guard_cp_put(&c);
    tx_guard_set_dial(c.hz);
    tx_guard_cp_sends(TXG_CP_ID_NONE);
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_FM, 0), TXG_CP_NOT);
    for (int m = 0; m < RADIO_MODES; m++) {     /* nothing known of what it sends (0): not in FM or a DV mode, even as asked */
        c.id = 0;
        c.mode = (uint8_t)m;
        tx_guard_cp_put(&c);
        tx_guard_cp_sends(0);
        CHECK_EQ(tx_guard_cp_why(c.tx_hz, m, 0), m == RADIO_FM || RADIO_MODE_DV(m) ? TXG_CP_NOT : TXG_OK);
    }
    c.mode = RADIO_FM;
    c.cc = 7;                           /* a hand change's color code; one not known never as the one before */
    tx_guard_cp_put(&c);
    for (int k = -2; k < 18; k++) {
        tx_guard_cp_hand(RADIO_DMR, 0x99, k);
        CHECK_EQ(tx_guard_cp_on(&b), 1);
        CHECK_EQ(b.cc, k >= 0 && k <= 15 ? k : (int)TXG_CP_CC_NONE);
    }
    b = c;
    c.cc = 0;
    c.id = 0x1234;
    c.tx_hz = 0;                        /* no TX frequency: receive only, said so or not */
    tx_guard_cp_put(&c);
    tx_guard_cp_sends(c.id);
    CHECK_EQ(tx_guard_cp_why(0, RADIO_FM, 0), TXG_CP_RX_ONLY);
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_CP_RX_ONLY);
    tx_guard_set_dial(c.hz + 5000);
    tx_guard_cp_left();

    c.tx_hz = 146340000;                /* changed by hand while the radio is not on it: not its */
    tx_guard_cp_put(&c);
    tx_guard_cp_hand(RADIO_USB, 0x99, 3);
    tx_guard_set_dial(c.hz);
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_FM, 0), TXG_OK);

    tx_guard_cp_pick();                 /* a request made before the pick's, carried out: not the pick's */
    b.hz = b.tx_hz = 147000000;
    tx_guard_cp_channel(&b);
    tx_guard_cp_asked(7);
    tx_guard_cp_drop();                 /* asked already: not given up, whoever says so */
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_FM, 0), TXG_CP_WAIT);
    CHECK(tx_guard_cp_waiting());
    tx_guard_cp_tuned(6, b.mode);
    CHECK(!tx_guard_cp_failed());
    CHECK_EQ(tx_guard_cp_why(c.tx_hz, RADIO_FM, 0), TXG_CP_WAIT);
    tx_guard_set_dial(146000000);       /* its own, the radio elsewhere: failed, and not on the channel before */
    tx_guard_cp_tuned(7, b.mode);
    CHECK(tx_guard_cp_failed());
    CHECK_EQ(tx_guard_cp_why(146000000, RADIO_FM, 0), TXG_CP_WAIT);
    tx_guard_cp_drop();                 /* nor one not carried out: what it set is not put back yet */
    CHECK_EQ(tx_guard_cp_why(146000000, RADIO_FM, 0), TXG_CP_WAIT);
    tx_guard_cp_left();
    CHECK_EQ(tx_guard_cp_why(146000000, RADIO_FM, 0), TXG_CP_WAIT);
    tx_guard_cp_back();
    CHECK(!tx_guard_cp_failed());
    CHECK(tx_guard_cp_vfo());
    tx_guard_cp_pick();                 /* one not asked yet: given up */
    CHECK(tx_guard_cp_waiting());
    tx_guard_cp_drop();
    CHECK(tx_guard_cp_vfo());
    c.rx_only = 1;                      /* off a channel, a pick begun before that leaving is done */
    tx_guard_cp_put(&c);
    tx_guard_set_dial(c.hz + 5000);
    tx_guard_cp_pick();
    tx_guard_cp_left();
    CHECK_EQ(tx_guard_cp_why(c.hz + 5000, RADIO_FM, 0), TXG_CP_WAIT);   /* the pick's end first */
    tx_guard_set_dial(c.hz);
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_CP_WAIT);
    tx_guard_cp_drop();
    CHECK(tx_guard_cp_vfo());           /* its settings went with it: back there by the dial, the VFO */
    tx_guard_cp_put(&c);                /* the radio still on it: it stays, a pick under way or not */
    tx_guard_cp_pick();
    tx_guard_cp_left();
    tx_guard_cp_drop();
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_CP_RX_ONLY);
    CHECK(tx_guard_cp_settled());       /* whose settings are in: the channel's; nobody's to say */
    tx_guard_cp_pick();
    CHECK(!tx_guard_cp_settled());
    tx_guard_cp_drop();
    tx_guard_set_dial(c.hz + 5000);
    CHECK(!tx_guard_cp_settled());
    tx_guard_set_dial(c.hz);
    c.rx_only = 0;                      /* a page's leaving refused, then an app on the channel by itself
                                           (cp_kit.c): SIMPLEX there is talk around again, not the VFO's */
    tx_guard_cp_put(&c);
    tx_guard_cp_sends(c.id);
    tx_guard_cp_around(1);
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_OK);
    tx_guard_cp_leave();
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_CP_WAIT);
    CHECK(!tx_guard_cp_settled());
    tx_guard_cp_tuned(8, c.mode);
    CHECK(!tx_guard_cp_settled());      /* on the channel, by its rules, the VFO's settings in */
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_CP_NOT);
    tx_guard_cp_put(&c);
    CHECK_EQ(tx_guard_cp_why(c.hz, RADIO_FM, 0), TXG_OK);
    tx_guard_cp_around(0);

    fresh();
    radio_cp_hand = 1;                  /* a change before the pick, not taken yet: not the channel's */
    {
        struct sbx_cp_channel f = made(MHZ(146.52), MHZ(146.52), RADIO_FM);

        CHECK_EQ(cp_tune(&f, 0), 0);
        CHECK_EQ(radio_cp_hand, 0);
        radio_turn();
        CHECK_EQ(key_up(), TXG_OK);
    }
}

/* ---- the seven findings of the review of 2026-12-25 */

/* a page begun on the VFO, a channel picked on that very frequency, the page
 * ends: the VFO's mode is not one chosen by hand on the channel */
static void page_from_vfo(void)
{
    static struct cp_tune_way w;
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.94), 0, RADIO_FM);
    struct settings me;

    a.ch = 20;
    rx.ch = 21;
    for (int how = 0; how < 6; how++) {
        const struct sbx_cp_channel *c = how & 1 ? &rx : &a;

        mine();
        tune(MHZ(146.94), RADIO_USB);
        me = force_of(&saved);
        cp_tune_from(&w);
        tune(MHZ(10), RADIO_AM);
        CHECK_EQ(cp_tune(c, 0), 0);
        if (how < 4)                            /* 4, 5: the page ends before the radio's turn */
            radio_turn();
        if (how == 2 || how == 3) {             /* a mode by hand on it: that one stays */
            tune(MHZ(146.94), RADIO_AM);
            CHECK_EQ(radio.mode, RADIO_AM);
        }
        if (!cp_tune_home(&w, w.hz, w.mode))
            radio_request(w.hz, w.mode);
        for (int i = 0; i < 4; i++)
            home_turn();
        CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, c->ch);
        CHECK_EQ(radio.hz, MHZ(146.94));
        CHECK_EQ(radio.mode, how == 2 || how == 3 ? RADIO_AM : RADIO_FM);
        CHECK_EQ(key_up(), how & 1 ? TXG_CP_RX_ONLY : TXG_OK);
        CHECK_EQ(how & 1 ? 0 : tx_now(), how & 1 ? 0 : MHZ(146.34));
        tune(MHZ(146.52), RADIO_FM);
        CHECK(set_is(&me));
    }
    /* left again before the page ends: where the page was, the VFO */
    mine();
    tune(MHZ(146.94), RADIO_USB);
    cp_tune_from(&w);
    tune(MHZ(10), RADIO_AM);
    pick_c(&a);
    tune(MHZ(146.52), RADIO_FM);
    CHECK_EQ(cp_tune_home(&w, w.hz, w.mode), 0);
    tune(w.hz, w.mode);
    CHECK_EQ(radio.mode, RADIO_USB);
    CHECK(tx_guard_cp_vfo());
}

/* a request for the same frequency between a pick and the radio's turn: the
 * channel, in its own mode; one that names a mode: that by hand on it, a
 * receive-only one receive only still */
static void pick_overtaken(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.94), 0, RADIO_FM), b;

    a.ch = 20;
    rx.ch = 21;
    b = fm_tone(MHZ(146.76), MHZ(146.16), 1000);
    for (int how = 0; how < 12; how++) {
        const struct sbx_cp_channel *c = how & 1 ? &rx : &a;
        int named = how & 2 ? RADIO_AM : -1;
        struct settings me = mine();

        if (how >= 8)
            pick_c(&b);                         /* from another channel */
        else if (how >= 4)
            tune(MHZ(146.94), RADIO_USB);       /* the VFO there already */
        else
            tune(14250000, RADIO_USB);
        CHECK_EQ(cp_tune(c, 0), 0);
        radio_request(MHZ(146.94), named);
        radio_turn();
        CHECK(!tx_guard_cp_waiting());
        CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, c->ch);
        CHECK_EQ(radio.mode, named < 0 ? RADIO_FM : named);
        CHECK_EQ(key_up(), how & 1 ? TXG_CP_RX_ONLY : TXG_OK);
        if (!(how & 1))
            CHECK_EQ(tx_now(), MHZ(146.34));
        radio_cp_hand = 1;                      /* a FILTER key: nothing more is let through */
        radio_turn();
        CHECK_EQ(key_up(), how & 1 ? TXG_CP_RX_ONLY : TXG_OK);
        tune(MHZ(146.52), RADIO_FM);
        CHECK(all_is(&me));
    }
}

/* a pick whose mode the radio refuses, on the frequency it is on: not
 * carried out, all of it back, a by-hand change after it as before */
static void pick_mode_refused(void)
{
    struct sbx_cp_channel dv = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", ""), f = made(MHZ(145.61), 0, RADIO_FM);

    dv.ch = 25;
    f.ch = 26;
    for (int from = 0; from < 2; from++) {
        struct settings on, me = mine();

        tune(MHZ(145.61), RADIO_FM);
        if (from)
            pick_c(&f);
        on = force_of(&saved);
        CHECK_EQ(cp_tune(&dv, 0), 0);
        can_set = 0;
        radio_turn();
        can_set = 1;
        CHECK_EQ(radio.mode, RADIO_FM);
        CHECK(all_is(&on));
        for (int i = 0; i < 2; i++) {
            if (from) {
                CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 26);
                CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
            } else {
                CHECK(tx_guard_cp_vfo());
                CHECK_EQ(key_up(), TXG_OK);
            }
            radio_cp_hand = 1;
            radio_turn();
        }
        tune(MHZ(146.52), RADIO_FM);
        CHECK(all_is(&me));
    }
}

/* DR's or DV MEMORY's retune refused, SIMPLEX chosen as it was asked: that is
 * not talk around chosen on the channel. Nothing goes out on the channel's
 * receive frequency, from the page's leaving on */
static void refused_on_simplex(void)
{
    struct sbx_cp_channel split = made(14200000, 14210000, RADIO_USB);

    for (int again = 0; again < 2; again++) {
        mine();
        pick_c(&split);
        CHECK_EQ(key_up(), TXG_OK);
        CHECK_EQ(tx_now(), 14210000);
        CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), 0);
        CHECK_EQ(key_up(), TXG_CP_WAIT);
        CHECK_EQ(cp_tune_stay(), 0);
        duplex_set(DUP_SIMPLEX);                /* the DUP key: his VFO's, as he sees it */
        duplex_store_dir(&saved);
        can_set = 0;
        tune(MHZ(145.61), RADIO_DV);
        can_set = 1;
        CHECK_EQ(radio.hz, 14200000);
        for (int i = 0; i < 3; i++) {           /* no GUI turn yet */
            CHECK(key_up() != TXG_OK || tx_now() == 14210000);
            radio_turn();
        }
        if (again) {                            /* a copy loaded: it stays so; the operator tunes away */
            held = 1;
            home_turn();
            CHECK(key_up() != TXG_OK || tx_now() == 14210000 || tx_guard_cp_vfo());
            held = 0;
        }
        for (int i = 0; i < 4; i++)
            home_turn();
        CHECK_EQ(cp_tune_channel() || again, 1);
        CHECK_EQ(key_up(), TXG_OK);
        if (cp_tune_channel()) {
            CHECK_EQ(tx_now(), 14210000);
            duplex_set(DUP_SIMPLEX);            /* now by hand on it: talk around, as ever */
            CHECK_EQ(key_up(), TXG_OK);
            CHECK_EQ(tx_now(), 14200000);
        }
        tune(MHZ(146.52), RADIO_FM);
        CHECK_EQ(key_up(), TXG_OK);
        CHECK_EQ(tx_now(), MHZ(146.52));        /* his SIMPLEX kept */
    }
}

/* the operator's own FM width: a narrow channel left by a page and another
 * picked before the radio's turn; and a FILTER key on the channel not taken
 * yet as a page leaves it for another mode */
static void own_width(void)
{
    struct sbx_cp_channel n = made(MHZ(146.58), MHZ(146.58), RADIO_FM), b = made(MHZ(146.76), MHZ(146.16), RADIO_FM);

    n.flags |= SBX_CP_FLAG_NARROW;
    for (int how = 0; how < 6; how++) {
        struct settings me = mine();            /* FIL3 */
        int mode = how & 1 ? RADIO_DV : RADIO_FM;

        CHECK_EQ(me.vs_filter[RADIO_FM], 3);
        pick_c(&n);
        CHECK_EQ(radio.filter, 1);
        if (how >= 2) {
            radio_want_filter = 0;              /* the FILTER key */
            radio_cp_hand = 1;
        }
        CHECK_EQ(cp_tune_leave(MHZ(147.5), mode), 0);
        CHECK_EQ(radio_want_filter, -1);
        CHECK_EQ(radio_filter_before, -1);
        if (how >= 4)
            can_set = 0;                        /* the page's retune refused, the channel by itself again */
        radio_request(MHZ(147.5), mode);
        if (how < 4) {
            CHECK_EQ(cp_tune(&b, 0), 0);
            radio_turn();
            CHECK_EQ(radio.filter, 0);
        } else {
            radio_turn();
            for (int i = 0; i < 3; i++)
                home_turn();
            CHECK_EQ(cp_tune_channel() != 0, 1);
            CHECK_EQ(radio.filter, 1);
            can_set = 1;
        }
        CHECK_EQ(on_card().vs_filter[RADIO_FM], 3);
        tune(MHZ(146.52), RADIO_FM);
        CHECK(all_is(&me));
        /* or another retune comes before the radio's turn, to another mode */
        pick_c(&n);
        CHECK_EQ(cp_tune_leave(MHZ(147.5), mode), 0);
        radio_request(MHZ(147.5), mode);
        tune(14250000, RADIO_USB);
        CHECK(tx_guard_cp_vfo());
        CHECK(set_is(&me));
        tune(MHZ(146.52), RADIO_FM);
        CHECK(all_is(&me));
    }
}

/* radio.c's key-up under way (tx_guard_keyed, before tx_on; radio_tx.on is
 * set only after it): no pick and no leaving gets in between tx_on's last
 * look at the channel and that */
/* the radio's turns (and voice_radio_poll's) between a page's leaving a
 * narrow channel and its retune, and after that was refused: the VFO's own
 * width stays in the settings, and on the card */
static void width_between(void)
{
    struct sbx_cp_channel n = made(MHZ(146.58), MHZ(146.58), RADIO_FM);

    n.flags |= SBX_CP_FLAG_NARROW;
    for (int refuse = 0; refuse < 2; refuse++) {
        struct settings me = mine();            /* FIL3 */

        pick_c(&n);
        CHECK_EQ(saved.vs_filter[RADIO_FM], 2);
        CHECK_EQ(cp_tune_leave(MHZ(147.5), RADIO_DV), 0);
        CHECK_EQ(radio.filter, 1);
        for (int i = 0; i < 2; i++) {
            radio_turn();
            CHECK_EQ(saved.vs_filter[RADIO_FM], 3);
        }
        can_set = !refuse;
        radio_request(MHZ(147.5), RADIO_DV);
        for (int i = 0; i < 2; i++) {
            radio_turn();
            CHECK_EQ(saved.vs_filter[RADIO_FM], 3);
            CHECK_EQ(on_card().vs_filter[RADIO_FM], 3);
        }
        can_set = 1;
        for (int i = 0; i < 3; i++)
            home_turn();                        /* refused: the channel by itself again */
        CHECK_EQ(cp_tune_channel() != 0, refuse);
        CHECK_EQ(on_card().vs_filter[RADIO_FM], 3);
        tune(MHZ(146.52), RADIO_FM);
        CHECK(all_is(&me));
        CHECK_EQ(radio.filter, 2);
    }
}

/* and a page leaving the narrow channel at any moment of the turn that
 * brings the radio to it */
static int leave_at, leave_done, leave_off, left_now;   /* @leave_off: of the turn that takes it off again */
static void leave_then(void)
{
    if (leave_done || --leave_at >= 0)
        return;
    leave_done = 1;
    left_now = !cp_tune_leave(MHZ(147.5), RADIO_DV);
    if (left_now)
        radio_request(MHZ(147.5), RADIO_DV);
}

static void width_in_turn(void)
{
    struct sbx_cp_channel n = made(MHZ(146.58), MHZ(146.58), RADIO_FM);
    int left_n = 0;

    n.flags |= SBX_CP_FLAG_NARROW;
    for (int at = 0, more = 1; more; at++) {
        CHECK_EQ(cp_tune(&n, 0), 0);
        if (leave_off) {
            radio_turn();
            radio_request(MHZ(146.94), -1);
        }
        leave_at = at;
        leave_done = 0;
        between = leave_then;
        radio_turn();
        between = 0;
        more = leave_done;
        left_n += more && !cp_tune_channel();
        for (int i = 0; i < 2; i++)
            radio_turn();
        if (!cp_tune_channel()) {
            CHECK_EQ(radio.hz, leave_done && left_now ? MHZ(147.5) : MHZ(146.94));
            CHECK_EQ(radio_mode_filter(RADIO_FM), 2);
            CHECK_EQ(on_card().vs_filter[RADIO_FM], 3);
        }
        tune(MHZ(146.52), RADIO_FM);
        radio_turn();
        CHECK_EQ(radio.filter, 2);
        CHECK_EQ(saved.vs_filter[RADIO_FM], 3);
    }
    CHECK(left_n >= 3);
}

/* CI-V or TCI name a mode while the radio finds it cannot go to a channel
 * picked: a mode for where he is, never his VFO on the channel's frequency.
 * A frequency named meanwhile is asked as ever */
static int late_n, late_how;
static void late_mode(void)
{
    if (!late_n || --late_n)
        return;
    if (late_how == 2)
        CHECK(radio_request_hz(MHZ(147.5)));
    if (late_how != 3)
        CHECK(radio_request_mode(RADIO_DV, -1));
    if (late_how)
        CHECK(radio_request_mode(RADIO_AM, -1));
    if (late_how == 3)
        CHECK(radio_request_hz(MHZ(147.5)));
}

static void refused_then_mode(void)
{
    struct sbx_cp_channel a = made(MHZ(146.58), 0, RADIO_FM), b = made(MHZ(442.0), MHZ(442.0), RADIO_FM);

    for (int from = 0; from < 2; from++)
        for (late_how = 0; late_how < 4; late_how++) {
            struct settings me = mine();
            uint32_t at = from ? MHZ(146.58) : MHZ(146.52), to = late_how >= 2 ? MHZ(147.5) : at;

            if (from)
                pick_c(&a);
            can_set = 0;
            CHECK_EQ(cp_tune(&b, 0), 0);
            if (late_how == 1)          /* one mode before the radio's turn, one in it */
                CHECK(radio_request_mode(RADIO_USB, -1));
            late_n = 1;                 /* taken, and about to be refused */
            between = late_mode;
            radio_turn();
            between = 0;
            can_set = 1;
            for (int i = 0; i < 3; i++) {
                radio_turn();
                CHECK_EQ(radio.hz, to);
            }
            CHECK_EQ(radio.mode, late_how ? RADIO_AM : RADIO_DV);
            CHECK(!tx_guard_cp_waiting() && !tx_guard_cp_failed());
            CHECK_EQ(cp_tune_channel() != 0, from && late_how < 2);
            if (from && late_how < 2)
                CHECK(key_up() != TXG_OK);      /* the receive-only one still */
            tune(MHZ(146.52), RADIO_FM);
            CHECK(all_is(&me));
        }
}

/* the operator's change on a channel, asked at any moment of a turn: what
 * the channel sends from then on, at the latest after the turn that takes
 * it. @hand_who: CI-V's 06 with a filter, the FILTER key, the TONE key, the
 * FILTER key with the TONE key's change before it */
static int hand_who, hand_at, hand_did, hand_f;
static void hand_asked(void)
{
    if (hand_did || --hand_at >= 0)
        return;
    hand_did = 1;
    if (hand_who == 0)
        CHECK(radio_request_mode(RADIO_FM, hand_f));
    if (hand_who == 1 || hand_who == 3)
        radio_want_filter = hand_f;
    if (hand_who >= 2)
        radio_tone.ctcss ^= 1;
    if (hand_who)
        radio_cp_hand = 1;
}

/* @turn 0: nothing asked before; 1 a mode (the same) asked, 2 a filter too */
static void hand_any_time(void)
{
    struct sbx_cp_channel n = made(MHZ(146.58), MHZ(146.58), RADIO_FM);

    n.tx_sq_kind = SBX_CP_SQ_TONE;
    n.tx_sq_value = 1000;
    for (int rx_only = 0; rx_only < 2; rx_only++)
        for (hand_who = 0; hand_who < 4; hand_who++)
            for (int turn = 0; turn < 3; turn++)
                for (int at = 0, more = 1; more; at++) {
                    struct settings me = mine();

                    if (rx_only)
                        n.tx_hz = 0;
                    pick_c(&n);
                    CHECK_EQ(radio.filter, 0);
                    CHECK_EQ(key_up(), rx_only ? TXG_CP_RX_ONLY : TXG_OK);
                    if (turn)
                        CHECK(radio_request_mode(RADIO_FM, turn == 2 ? 2 : -1));
                    hand_f = 1;
                    hand_at = at;
                    hand_did = 0;
                    between = hand_asked;
                    radio_turn();
                    between = 0;
                    more = hand_did;
                    radio_turn();
                    CHECK_EQ(radio_cp_hand, 0);         /* never left waiting */
                    if (hand_who != 2 && more)
                        CHECK_EQ(radio.filter, 1);
                    CHECK_EQ(key_up(), rx_only ? TXG_CP_RX_ONLY : TXG_OK);
                    radio_tone.ctcss ^= 2;              /* and still held to it */
                    CHECK(key_up() != TXG_OK);
                    tune(MHZ(146.52), RADIO_FM);
                    CHECK(all_is(&me));
                }
}

/* the same, then a page leaves and the radio refuses: on the channel by its
 * rules, the VFO's settings in. Not the channel's to send, then or later */
static void hand_then_left(void)
{
    struct sbx_cp_channel n = made(MHZ(146.58), MHZ(146.58), RADIO_FM);

    n.tx_sq_kind = SBX_CP_SQ_TONE;
    n.tx_sq_value = 1000;
    for (hand_who = 0; hand_who < 4; hand_who++)
        for (int late = 0; late < 2; late++)
            for (int at = 0, more = 1; more; at++) {
                mine();
                duplex_clear();                 /* his VFO on the channel would send where the channel does */
                pick_c(&n);
                hand_f = 1;
                hand_at = at;
                hand_did = 0;
                between = hand_asked;
                if (!late) {
                    radio_turn();
                    between = 0;
                }
                CHECK_EQ(cp_tune_leave(MHZ(147.5), RADIO_DV), 0);
                can_set = 0;
                radio_request(MHZ(147.5), RADIO_DV);
                for (int i = 0; i < 3; i++) {
                    radio_turn();
                    CHECK_EQ(radio.hz, MHZ(146.58));
                    CHECK(key_up() != TXG_OK);
                }
                between = 0;
                radio_turn();                   /* one asked at the last moment */
                CHECK(key_up() != TXG_OK);
                can_set = 1;
                more = hand_did;
                CHECK_EQ(radio_cp_hand, 0);
                tune(MHZ(146.52), RADIO_FM);
            }
}

/* a pick in the middle of a turn, and a change by hand on it at once: the
 * channel's, not lost while the pick is on its way */
static struct sbx_cp_channel hand_ch;
static void hand_pick(void)
{
    if (hand_did || --hand_at >= 0)
        return;
    hand_did = 1;
    CHECK_EQ(cp_tune(&hand_ch, 0), 0);
    if (hand_ch.mode == RADIO_DMR) {            /* no width asked with this one */
        struct dv_tx_cfg t;

        dv_tx_load(&t, &saved);
        t.dmr_tg = 4321;
        dv_tx_store(&t, &saved);
    } else {
        radio_tone.ctcss ^= 1;
    }
    radio_cp_hand = 1;
}

/* FM and its width asked by CI-V from another mode, in the middle of a turn:
 * the width waits for the mode */
static void hand_mode(void)
{
    if (hand_did || --hand_at >= 0)
        return;
    hand_did = 1;
    CHECK(radio_request_mode(RADIO_FM, 0));
}

static void hand_with_request(void)
{
    for (int how = 0; how < 3; how++) {
        hand_ch = made(MHZ(146.58), MHZ(146.58), how == 2 ? RADIO_DMR : RADIO_FM);
        hand_ch.tx_sq_kind = how == 2 ? SBX_CP_SQ_NONE : SBX_CP_SQ_TONE;
        hand_ch.tx_sq_value = how == 2 ? 0 : 1000;
        if (how == 2) {
            hand_ch.code_a = 1;
            hand_ch.dest_kind = SBX_CP_KIND_GROUP;
            hand_ch.dest_id = 1234;
        }
        for (int at = 0, more = 1; more; at++) {
            mine();                             /* FIL3 */
            if (how == 1)
                tune(MHZ(146.52), RADIO_USB);
            hand_at = at;
            hand_did = 0;
            between = how == 1 ? hand_mode : hand_pick;
            radio_turn();
            between = 0;
            more = hand_did;
            for (int i = 0; i < 2; i++)
                radio_turn();
            CHECK_EQ(radio_cp_hand, 0);
            if (more && how == 1) {
                CHECK_EQ(radio.mode, RADIO_FM);
                CHECK_EQ(radio.filter, 0);
            } else if (more) {
                CHECK_EQ(cp_tune_channel() != 0, 1);
                CHECK_EQ(key_up(), TXG_OK);
            }
            tune(MHZ(146.52), RADIO_FM);
        }
    }
}

static void pick_in_key_up(void)
{
    struct sbx_cp_channel a = fm_tone(MHZ(146.94), MHZ(146.34), 1000), rx = made(MHZ(146.58), 0, RADIO_FM);
    struct settings me = mine();

    CHECK_EQ(key_up(), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(cp_tune(&rx, 0), -2);
    CHECK_EQ(tx_guard_cp_waiting(), 0);
    CHECK(all_is(&me));
    tx_guard_keyed(0);
    pick_c(&a);
    me = force_of(&saved);
    CHECK_EQ(key_up(), TXG_OK);
    tx_guard_keyed(1);
    CHECK_EQ(cp_tune(&rx, 0), -2);
    CHECK_EQ(cp_tune_leave(MHZ(145.61), RADIO_DV), -2);
    CHECK_EQ(cuts(MHZ(146.34)), TXG_OK);
    CHECK(all_is(&me));
    tx_guard_keyed(0);
    CHECK_EQ(cp_tune(&rx, 0), 0);
    radio_turn();
    CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
}

/* a page's way home to a D-STAR channel: on its frequency, its mode refused
 * and nowhere to go back to: its rules, and receive only; nothing changed by
 * hand there makes it transmit */
static void home_mode_refused(void)
{
    struct sbx_cp_channel dv = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    struct settings me = mine();
    struct tx_guard_cp_ch g;

    dv.ch = 25;
    pick_c(&dv);
    cp_tune_from(&gap_from);
    tune(MHZ(28.4), RADIO_CW);
    CHECK_EQ(cp_tune_home(&gap_from, MHZ(145.61), RADIO_FM), 1);
    radio_turn();
    CHECK_EQ(radio.hz, MHZ(145.61));
    CHECK_EQ(radio.mode, RADIO_FM);
    can_set = 0;
    CHECK_EQ(cp_tune_home_poll(), CPT_HOME_BACK);
    radio_turn();
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK_EQ(tx_guard_cp_on(&g), 1);
    for (int i = 0; i < 3; i++) {
        for (int src = 0; src < TXG_SRC_N; src++)
            CHECK(key_src(src) != TXG_OK);
        CHECK_EQ(key_up(), TXG_CP_RX_ONLY);
        radio_cp_hand = 1;                      /* a tone, a width: its own from then on, receive only stays */
        radio_turn();
    }
    can_set = 1;
    tune(MHZ(146.52), RADIO_FM);
    CHECK(tx_guard_cp_vfo());
    CHECK(all_is(&me));
}

/* the mode named by hand on a pick's own frequency is that pick's alone:
 * the next pick there, its mode refused, is not carried out by it */
static void named_for_one_pick(void)
{
    struct sbx_cp_channel a = made(MHZ(145.61), MHZ(145.61), RADIO_FM), dv = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    struct settings me = mine(), on;

    a.ch = 26;
    dv.ch = 25;
    CHECK_EQ(cp_tune(&a, 0), 0);
    tune(MHZ(145.61), RADIO_USB);               /* before the radio's turn: on the channel, the mode by hand */
    CHECK_EQ(radio.mode, RADIO_USB);
    CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 26);
    CHECK_EQ(key_up(), TXG_OK);
    on = force_of(&saved);
    CHECK_EQ(cp_tune(&dv, 0), 0);
    can_set = 0;
    radio_turn();
    can_set = 1;
    CHECK_EQ(cp_tune_channel() ? cp_tune_channel()->ch : 0, 26);
    CHECK(all_is(&on));
    tune(MHZ(146.52), RADIO_FM);
    CHECK(all_is(&me));
}

/* a pick on the frequency the radio is on, and right after it a mode by
 * name for another frequency, refused: the pick was not carried out, and
 * that mode not one chosen on the channel */
static void named_for_elsewhere(void)
{
    struct sbx_cp_channel dv = dstar(MHZ(145.61), MHZ(145.61), "Q1BBB", "", "");
    struct settings me;

    mine();
    tune(MHZ(145.61), RADIO_USB);
    me = force_of(&saved);
    CHECK_EQ(cp_tune(&dv, 0), 0);
    can_set = 0;
    tune(MHZ(147.5), RADIO_USB);
    can_set = 1;
    CHECK_EQ(radio.hz, MHZ(145.61));
    radio_turn();
    CHECK(tx_guard_cp_vfo());
    CHECK(!cp_tune_channel());
    CHECK(all_is(&me));
    tune(MHZ(146.52), RADIO_FM);
}

/* the GUI task in the middle of the radio task's question what a DV key-up
 * sends: a setting changed, and the TX mark asking the same (radio.c
 * radio_tx_possible). Each has the answer of what it read */
static int look_mode;
static uint32_t looked;
static void he_looks(void)
{
    memcpy(saved.dv_ur, "Q9ZZZ   ", 8);
    saved.dvtx_dmr_tg = 9990;
    looked = cp_tune_sends(look_mode, TXG_SRC_MIC, 1);
}

static void two_ask(void)
{
    static const int modes[] = { RADIO_DV, RADIO_DMR };
    struct settings was_saved = saved;

    memcpy(saved.dv_ur, "CQCQCQ  ", 8);
    for (unsigned i = 0; i < sizeof modes / sizeof modes[0]; i++) {
        struct settings before = saved;
        uint32_t a, b;

        look_mode = modes[i];
        a = cp_tune_sends(modes[i], TXG_SRC_MIC, 0);
        he_looks();
        b = looked;
        CHECK(modes[i] != RADIO_DV || a != b);
        saved = before;
        got = he_looks;
        CHECK_EQ(cp_tune_sends(modes[i], TXG_SRC_MIC, 0), a);
        CHECK(!got);
        CHECK_EQ(looked, b);
        saved = before;
    }
    saved = was_saved;
}

int main(void)
{
    power_on();
    open_golden();
    golden_channels();
    tx_off_first();
    leaving();
    away();
    from_channel();
    by_hand();
    all_sources();
    dv_ids();
    own_tone();
    own_route();
    for (int from = 0; from < 3; from++) {
        pick_refused(0, from);
        pick_refused(1, from);
    }
    no_pick();
    keyed_stays();
    page_route();
    rules();
    restart();
    crc();
    borrowed();
    two_borrow();
    left_held();
    commands();
    home_from_a_gap();
    width_asked();
    sent_cc();
    carried();
    any_order();
    any_page();
    refused_retunes();
    refused_begins();
    unread_then_picked();
    held_on_its_frequency();
    left_for_good();
    left_settings_too();
    refused_then_dialled();
    five_borrowers();
    page_from_vfo();
    pick_overtaken();
    pick_mode_refused();
    refused_on_simplex();
    own_width();
    width_between();
    width_in_turn();
    leave_off = 1;
    width_in_turn();
    leave_off = 0;
    refused_then_mode();
    hand_any_time();
    hand_then_left();
    hand_with_request();
    pick_in_key_up();
    two_ask();
    home_mode_refused();
    named_for_one_pick();
    named_for_elsewhere();
    CHECK_EQ(sets, 0);                          /* settings_update only, throughout */
    sbx_cp_done(mem);
    guard_alone();
    return check_done("cp_tune");
}
