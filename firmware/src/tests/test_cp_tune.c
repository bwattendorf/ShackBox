/* A code plug channel picked (app/cp_tune.c): the golden own.bin's
 * channels (made-up data) through the library's PC build, each set
 * through the radio's own setters (duplex.c, txfreq.c, tone_sql.c,
 * dv_tx.c, dv_filter.c, dv_cs.c: the real ones), and tx_guard.c (the real
 * one) deciding every key-up after the pick:
 *   - Transmit stays OFF at power-on, whatever is picked;
 *   - a channel whose TX is off is refused at every key-up while the radio
 *     is on it (TXG_CP_RX_ONLY), let go once tuned elsewhere;
 *   - a channel whose TX is outside the band plan (the golden's 12,
 *     150.000 MHz, its TX on in the file) is refused there at the key-up
 *     after the pick (TXG_OUT_OF_BAND): the code plug never widens a
 *     band edge;
 *   - the power cap is not touched. */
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

/* ---- the radio around it: what the setters' callers would be */
struct tone_cfg radio_tone;
struct radio_tx_state radio_tx;
volatile uint32_t radio_want_hz;
volatile int radio_want_mode = -1, radio_want_filter = -1;
static int requests, can_tune = 1, fm_filters = 3, follow = 1;
static struct settings saved;
static char cs[DV_CS_N][DV_CS_LEN + 1];
static int tone_saves;

void radio_request(uint32_t hz, int mode)
{
    requests++;
    if (follow)
        radio_want_hz = hz;
    radio_want_mode = mode;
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

void settings_get(struct settings *s)
{
    *s = saved;
}

void settings_set(const struct settings *s)
{
    saved = *s;
}

void radio_ui_tone_save(const struct tone_cfg *c)
{
    radio_tone = *c;
    tone_saves++;
}

void cs_save(int f, const char *v)
{
    if (f >= 0 && f < DV_CS_N)
        format(cs[f], sizeof cs[f], "%s", v);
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

/* channel @n picked: 0 and what was not set */
static unsigned pick(int n)
{
    struct sbx_cp_channel c = ch(n);
    unsigned ns = 0xFFFF;

    CHECK_EQ(cp_tune(&c, &ns), 0);
    cp_tune_watch();                    /* the remote task's turn */
    return ns;
}

/* the operator's PTT on the radio as it now is: tx_guard's word, at the
 * frequency the key-up would transmit on (duplex, then dTX/SPLIT, as
 * radio.c radio_tx_freq has it) */
static int key_up(int mode)
{
    struct duplex_tx d;
    uint32_t tx = 0;

    duplex_plan(TXG_SRC_MIC, mode, radio_want_hz, radio_want_hz, &d);
    if (txfreq_plan(TXG_SRC_MIC, mode, radio_want_hz, d.tx_hz, 0, &tx) != TXF_OK)
        return TXG_TX_FREQ;
    return tx_guard_may_key(TXG_SRC_MIC, tx, mode, 0);
}

int main(void)
{
    struct dv_tx_cfg t;
    struct sbx_cp_channel c;
    unsigned ns;
    int pct;

    tx_guard_init();                    /* power-on: the US plan, Transmit OFF */
    duplex_init();
    txfreq_init();
    dv_tx_lock_all();
    open_golden();
    pct = tx_guard_max_power();

    /* Transmit OFF at power-on stays OFF whatever is picked */
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(tx_guard_cp_rx(), 0);
    pick(10);
    CHECK_EQ(radio_want_hz, MHZ(146.52));
    CHECK_EQ(key_up(RADIO_FM), TXG_TX_OFF);
    pick(1);
    pick(2);
    pick(11);
    CHECK_EQ(tx_guard_enabled(), 0);
    CHECK_EQ(key_up(RADIO_WFM), TXG_TX_OFF);    /* Transmit OFF first, as ever */
    CHECK_EQ(tx_guard_max_power(), pct);

    /* the operator turns Transmit ON (SET > Function), as on the radio */
    tx_guard_set_enabled(1);

    /* 1: FM 146.940, DUP- 600 kHz, 100.0 Hz both ways (TSQL) */
    requests = 0;
    ns = pick(1);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(requests, 1);
    CHECK_EQ(radio_want_hz, MHZ(146.94));
    CHECK_EQ(radio_want_mode, RADIO_FM);
    CHECK_EQ(duplex_get(), DUP_MINUS);
    CHECK_EQ(duplex_offset(DUP_BAND_2M), 600000u);
    CHECK_EQ(txfreq_split(), 0);
    CHECK_EQ(radio_tone.mode, TONE_TSQL);
    CHECK_EQ(tone_ctcss_dhz[radio_tone.ctcss], 1000);
    CHECK_EQ(radio_want_filter, 0);     /* FM wide */
    CHECK_EQ(saved.dup_dir != 0, 1);    /* kept in the settings (duplex_store) */
    CHECK_EQ(tx_guard_cp_rx(), 0);
    CHECK_EQ(key_up(RADIO_FM), TXG_OK); /* 146.340: inside the plan, the operator's PTT */

    /* 2: DMR 442.0125 +5 MHz, CC 1, TS 2, talk group 9 */
    ns = pick(2);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(radio_want_mode, RADIO_DMR);
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(duplex_offset(DUP_BAND_70CM), 5000000u);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.dmr_cc, 1);
    CHECK_EQ(t.dmr_tg, 9u);
    CHECK_EQ(t.dmr_contact, 0u);
    CHECK_EQ(dv_filter.dmr_cc, 1);
    CHECK_EQ(dv_filter.dmr_ts, 2);
    CHECK_EQ(saved.dv_dmr_cc, 2);       /* the filter saved too (colour code + 1) */
    CHECK_EQ(key_up(RADIO_DMR), TXG_OK);

    /* 3: D-STAR CQCQCQ through Q1RPT B; 4: linking REF999 C */
    pick(3);
    CHECK_EQ(radio_want_mode, RADIO_DV);
    CHECK_STR(cs[DV_CS_UR], "CQCQCQ  ");
    CHECK_STR(cs[DV_CS_R1], "Q1RPT  B");
    CHECK_STR(cs[DV_CS_R2], "Q1RPT  G");
    CHECK_EQ(duplex_get(), DUP_MINUS);
    ns = pick(4);
    CHECK_EQ(ns, 0u);
    CHECK_STR(cs[DV_CS_UR], "REF999CL");

    /* 5: YSF DG-ID 10 sent, all listened for */
    pick(5);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.ysf_dgid, 10);
    CHECK_EQ(dv_filter.ysf_dgid, 0);

    /* 6: P25 NAC 293, talk group 10200 */
    pick(6);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.p25_nac, 0x293);
    CHECK_EQ(t.p25_tg, 10200);
    CHECK_EQ(dv_filter.p25_nac, 0x293);

    /* 7: NXDN RAN 1, group 65000 */
    pick(7);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.nxdn_ran, 1);
    CHECK_EQ(t.nxdn_grp, 65000);
    CHECK_EQ(dv_filter.nxdn_ran, 1);

    /* 8: M17 CAN 5 to a reflector (the hotspot's: said); 9: to a call */
    ns = pick(8);
    CHECK_EQ(ns & CPT_N_DV, CPT_N_DV);
    dv_tx_load(&t, &saved);
    CHECK_EQ(t.m17_can, 5);
    CHECK_EQ(dv_filter.m17_can, 5);
    ns = pick(9);
    CHECK_EQ(ns, 0u);
    dv_tx_load(&t, &saved);
    CHECK_STR(t.m17_dst, "Q1BBB");
    CHECK_EQ(t.m17_can, 0);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);

    /* 13: NFM 446.000 DCS 023 both ways: DTCS, the narrow filter */
    ns = pick(13);
    CHECK_EQ(ns, 0u);
    CHECK_EQ(radio_tone.mode, TONE_DTCS);
    CHECK_EQ(radio_tone.dcs, 023);
    CHECK_EQ(radio_tone.dcs_inv, 0);
    CHECK_EQ(radio_want_filter, 1);
    fm_filters = 0;                     /* a radio with no FM filter to choose: said */
    ns = pick(13);
    CHECK_EQ(ns & CPT_N_NARROW, CPT_N_NARROW);
    fm_filters = 3;

    /* 11: WFM 162.550, TX off: every key-up refused while on it */
    ns = pick(11);
    CHECK_EQ(tx_guard_cp_rx(), 1);
    CHECK_EQ(duplex_get(), DUP_SIMPLEX);
    CHECK_EQ(key_up(RADIO_WFM), TXG_CP_RX_ONLY);
    CHECK_EQ(key_up(RADIO_FM), TXG_CP_RX_ONLY);     /* another mode there too */
    CHECK_EQ(tx_guard_may_key(TXG_SRC_FT8, MHZ(14.074), RADIO_USB, 1), TXG_CP_RX_ONLY);    /* and every source */
    CHECK_STR(tx_guard_why_text(TXG_CP_RX_ONLY), "code plug channel: receive only");
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_rx(), 1);      /* still on it */
    radio_request(MHZ(146.52), RADIO_FM);   /* the operator tunes off it */
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_rx(), 0);
    CHECK_EQ(key_up(RADIO_FM), TXG_OK);

    /* the refusal holds until the radio has been asked there: a turn of
     * the remote task between the pick and its radio_request lets nothing go */
    follow = 0;
    c = ch(11);
    CHECK_EQ(cp_tune(&c, &ns), 0);      /* radio_want_hz still 146.52: as if not there yet */
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_rx(), 1);
    follow = 1;
    radio_want_hz = c.rx_hz;            /* there now */
    cp_tune_watch();
    CHECK_EQ(tx_guard_cp_rx(), 1);
    /* a channel whose TX is on picked after it: let go at once */
    pick(10);
    CHECK_EQ(tx_guard_cp_rx(), 0);
    /* not saved: off again at the next start */
    pick(11);
    tx_guard_init();
    CHECK_EQ(tx_guard_cp_rx(), 0);
    CHECK_EQ(tx_guard_enabled(), 0);
    tx_guard_set_enabled(1);

    /* 12: "Out of band", FM 150.000, its TX on in the file: picked, and
     * the band plan refuses the key-up there (TXG_OUT_OF_BAND) */
    c = ch(12);
    CHECK_EQ(c.tx_hz, MHZ(150.0));
    CHECK_EQ(c.flags & SBX_CP_FLAG_TX_OFF, 0);
    ns = pick(12);
    CHECK_EQ(radio_want_hz, MHZ(150.0));
    CHECK_EQ(tx_guard_cp_rx(), 0);
    CHECK_EQ(key_up(RADIO_FM), TXG_OUT_OF_BAND);
    /* the same with its TX OFF flag: receive only first */
    c.flags |= SBX_CP_FLAG_TX_OFF;
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(key_up(RADIO_FM), TXG_CP_RX_ONLY);
    /* an output inside the band whose input is not: 147.990 DUP+ 600 kHz
     * transmits on 148.590, refused there */
    c.flags &= (uint8_t)~SBX_CP_FLAG_TX_OFF;
    c.rx_hz = MHZ(147.99);
    c.tx_hz = MHZ(148.59);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(duplex_get(), DUP_PLUS);
    CHECK_EQ(key_up(RADIO_FM), TXG_OUT_OF_BAND);
    /* a TX across the bands: a split, refused at the key-up (no cross-band split) */
    c.rx_hz = MHZ(146.52);
    c.tx_hz = MHZ(446.0);
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(txfreq_split(), 1);
    CHECK_EQ(txfreq_split_hz(), MHZ(446.0));
    CHECK(key_up(RADIO_FM) != TXG_OK);
    CHECK_EQ(tx_guard_max_power(), pct);        /* the power cap as it was */

    /* transmitting: nothing changed under it */
    radio_tx.on = 1;
    requests = 0;
    c = ch(11);
    CHECK_EQ(cp_tune(&c, &ns), -2);
    CHECK_EQ(requests, 0);
    CHECK_EQ(tx_guard_cp_rx(), 0);
    CHECK_EQ(txfreq_split(), 1);
    radio_tx.on = 0;

    /* the radio cannot receive it: nothing changed */
    can_tune = 0;
    requests = 0;
    c = ch(1);
    CHECK_EQ(cp_tune(&c, &ns), -1);
    CHECK_EQ(requests, 0);
    CHECK_EQ(txfreq_split(), 1);
    can_tune = 1;

    /* a tone the radio does not have: the rest set, the tone said */
    c = ch(1);
    c.tx_sq_value = c.rx_sq_value = 777;        /* 77.7 Hz: not a standard tone */
    tone_saves = 0;
    CHECK_EQ(cp_tune(&c, &ns), 0);
    CHECK_EQ(ns & CPT_N_TONE, CPT_N_TONE);
    CHECK_EQ(tone_saves, 0);
    CHECK_EQ(duplex_get(), DUP_MINUS);

    sbx_cp_done(mem);
    return check_done("cp_tune");
}
