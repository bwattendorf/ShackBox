/* remote/dsp_cmd.c's "tx" command with no words: the meter read-out, and
 * argv never read. A bare "tx" once read its argv[0] (the "ref" check
 * without an argc test) and stopped APP.BIN on the radio with a data abort
 * in same_text; here argv is NULL, so any read of it stops the test. The
 * rest of what dsp_cmd.c links: stand-ins, nothing on the air.
 *
 * Also the "dsp pins" / "dsp pins-reset" split and the receive-only
 * "rxcheck": "dsp pins" must only read the pin levels (never reset the
 * SHARC), "dsp pins-reset" keeps the old reset-and-show, and "rxcheck"
 * watches the radio task's state and says whether the DSP answers, whether
 * status words arrive and whether the S-meter moves, with an on-screen note
 * when the DSP stops answering. */
#include <stdio.h>
#include "host.h"
#include "../remote/dsp_cmd.c"

/* ---------------------------------------------- remote/console.c's own */

int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

uint32_t parse_number(const char *s, int base, int *ok)
{
    uint32_t v = 0;
    int n = 0;

    for (; *s; s++, n++) {
        int d = *s >= '0' && *s <= '9' ? *s - '0' : *s >= 'a' && *s <= 'f' ? *s - 'a' + 10 :
                *s >= 'A' && *s <= 'F' ? *s - 'A' + 10 : 99;

        if (d >= base || n >= (base == 16 ? 8 : 9)) {
            *ok = 0;
            return 0;
        }
        v = v * base + d;
    }
    *ok = n > 0;
    return v;
}

int remote_local(void) { return 1; }

/* ------------------------------------------------ the radio, at rest */

struct radio_state radio;
struct radio_tx_state radio_tx;
volatile int radio_audio_out, radio_comp_on, radio_comp_level, radio_hold, radio_held;
int radio_fpga_ours, radio_ref = 0x123, radio_tx_fidv, radio_tx_didv, radio_tx_level;
int radio_tx_drive = -1, radio_tx_power = 50;
struct radio_link_stats radio_link;
volatile int radio_mic_gain, radio_status_on, radio_sub_readings;
volatile int radio_sub_cmd, radio_sub_reg, radio_sub_val;
volatile int radio_want_tx, radio_want_dsp_flash, radio_want_volume;
volatile uint32_t radio_want_hz;
uint32_t radio_words[RADIO_WORDS];
unsigned radio_words_n;
static int ref_trims;

void radio_ref_trim(int v) { ref_trims++; radio_ref = v; }
void radio_request(uint32_t hz, int mode) {}
int radio_restart(uint32_t hz, int mode) { return 0; }
void radio_sql(int v) {}
void radio_sub_resend(void) {}
int radio_af_is_bt(void) { return 0; }
int radio_tx_alc_pct(int band, int alcl) { return 0; }
void radio_tx_ask(int seconds, int src) {}
int radio_tx_gamma(int band, int forl, int refl) { return -1; }
int radio_tx_id_ma(int idl) { return 0; }
int radio_tx_po_mw(int band, int forl) { return -1; }
int radio_tx_swr_x10(int gamma) { return 0; }

static uint8_t regs[0x40];
const uint8_t *sublink_regs(void) { return regs; }

/* ------------------------------------------------------ the transmit guard */

int tx_guard_ask_s(int src, int sec) { return sec; }
int tx_guard_bench4m(int on, int local) { return 0; }
int tx_guard_bench4m_on(void) { return 0; }
int tx_guard_bench60m(int pct, int local) { return 0; }
int tx_guard_bench60m_on(void) { return 0; }
int tx_guard_bench630m(int pct, int local) { return 0; }
int tx_guard_bench630m_on(void) { return 0; }
int tx_guard_ceiling(void) { return 100; }
int tx_guard_clear(void) { return 0; }
int tx_guard_console_ok(const char *word, int local) { return 1; }
int tx_guard_enabled(void) { return 0; }
int tx_guard_expert(void) { return 0; }
int tx_guard_folded(void) { return 0; }
int tx_guard_held(void) { return 0; }
uint32_t tx_guard_idle_ms(void) { return 0; }
int tx_guard_hand(void) { return 1; }
int tx_guard_latched(void) { return 0; }
int tx_guard_max_power(void) { return 100; }
int tx_guard_hotspot_power(void) { return 1; }
int tx_guard_power(int pct) { return pct; }
int tx_guard_ptt_lock(void) { return 0; }
int tx_guard_radio_jp(void) { return 0; }
int tx_guard_radio_plan(void) { return 0; }
static int raw_allowed;                 /* raw hardware writes allowed (USB, Transmit ON) */
int tx_guard_raw_ok(int local) { return raw_allowed; }
const char *tx_guard_raw_why(int local) { return raw_allowed ? 0 : "nobody touched the radio"; }
int tx_guard_region(void) { return 0; }
const char *tx_guard_region_name(int region) { return "us"; }
int tx_guard_region_of_name(const char *name) { return -1; }
int tx_guard_region_saved(int region) { return 0; }
int tx_guard_set_expert(int on, int local) { return 0; }
void tx_guard_set_ptt_lock(int on) {}
int tx_guard_set_region(int region, int local) { return 0; }
void tx_guard_set_tot(int min) {}
static int guard_fpga = -1;             /* the last told */
void tx_guard_test_fpga(int running) { guard_fpga = running; }
int tx_guard_test_fpga_state(void) { return 0; }
int tx_guard_tot_min(void) { return 0; }
const char *tx_guard_why_text(int why) { return "?"; }
/* the PA's temperature and the supply, as told below ("tx temp") */
static struct tx_guard_thermal therm = { .counts = 92, .real = 92, .forced = -1, .age_ms = 40 };
static struct tx_guard_supply sup = { .power = TXG_PWR_DC, .dc = 1, .vdl = 645, .vdl_mv = 12575, .cal = 1, .forced = -1 };
static int forced = -2;                 /* the last tx_guard_temp_force; -2 none */
void tx_guard_thermal(struct tx_guard_thermal *t) { *t = therm; }
void tx_guard_supply(struct tx_guard_supply *s) { *s = sup; }
const char *tx_guard_thermal_text(void) { return "ok"; }
const char *tx_guard_ceiling_text(void) { return "Max TX Power"; }
int tx_guard_vdl_mv(int counts) { return counts * 19 + 400; }
int tx_guard_max_power_batt(void) { return 50; }
int tx_guard_temp_force(int counts, int local) { if (!local) return -1; forced = counts; return 0; }
int tx_guard_delay_step(int group) { return group; }
int tx_guard_delay_ms_of(int step) { return step ? 5 + 5 * step : 0; }
static int volt = -2;                   /* the last tx_guard_supply_force; -2 none */
int tx_guard_supply_force(int counts, int local) { if (!local) return -1; volt = counts; return 0; }

/* ------------------------------------------- the rest dsp_cmd.c links */

struct bt_state bt;
uint8_t bt_prefer[6];
void bt_frame_text(char *out, int size, int in, uint8_t cmd, const uint8_t *data, int n,
                   const uint8_t *const *known, int nknown) { if (size) out[0] = 0; }
int bt_ptt(void) { return 0; }
int bt_request(const uint8_t *cmd_data, int n) { return 0; }
void bt_start(void) {}
void bt_stop(void) {}

int dsp_boot_spbr, dsp_boot_gap_us, dsp_fast_spbr, dsp_from_sd, dsp_trace_n;
uint32_t dsp_fpga_head_at, dsp_fpga_data;
uint8_t dsp_fpga_head[16];
unsigned dsp_stale;
struct dsp_status dsp_status;
struct dsp_trace dsp_trace[DSP_TRACE_MAX];
int dsp_boot(struct dsp_boot_report *r, const struct dsp_image *img)
{
    memset(r, 0, sizeof *r);
    return 0;
}
const char *dsp_error(int e) { return "ok"; }
int dsp_flash(const uint8_t *cmd, int ncmd, uint8_t *buf, int n)
{
    memset(buf, 0xFF, n);
    return 0;
}
void dsp_flash_bb(const uint8_t *cmd, int ncmd, int n,
                  uint8_t pins[16][4], uint16_t *idle, uint16_t *selected)
{
    memset(pins, 0, 16 * sizeof pins[0]);
    *idle = *selected = 0;
}
static int configs, config_e, at_config[3];     /* our formats, the guard and the hold as the FPGA was loaded */
int dsp_fpga_config(uint32_t *bytes, const struct dsp_image *img)
{
    configs++;
    at_config[0] = radio_fpga_ours, at_config[1] = guard_fpga, at_config[2] = radio_hold;
    *bytes = 0;
    return config_e;
}
int dsp_has_data(void) { return 0; }
long dsp_load_answer(uint32_t w, int which) { return 0; }
uint32_t dsp_load_ask(int which) { return 0; }
void dsp_load_text(long avg, long most, char *out, int max) { if (max) out[0] = 0; }
static int pins_resets;                 /* dsp_pins(): the step that resets the SHARC */
void dsp_pins(void) { pins_resets++; }
int dsp_reload(const struct dsp_image *prog) { return 0; }
uint32_t dsp_version(int k) { return 0; }
uint32_t dsp_word(uint32_t w) { return 0; }

int fpga_test_config(const struct dsp_image *img, uint32_t *bytes) { return 0; }
void fpga_test_frm(uint32_t ms, uint32_t *edges, uint32_t *dt) { *edges = *dt = 0; }
void fpga_test_read(uint32_t *w, int n, uint32_t *at) {}
static int stock_loads;
int fpga_test_stock(const struct dsp_image *prog) { stock_loads++; return 0; }

struct gps_state gps;
int gps_request(const char *cmd) { return 0; }
void gps_set_on(int on) {}

struct play_stats play_stats;
int play_lag(void) { return -1; }
void play_start(void) {}
void play_stop(void) {}

void rf_dac(int which, int channel, uint8_t value) {}
void rf_frame(int which, const uint8_t *b) {}

volatile int scope_cap_n;
struct scope_check scope_check;
uint32_t scope_dv[SCOPE_DV];
volatile int scope_dv_n;
struct scope_snap scope_snap;
struct scope_stats scope_stats;
volatile uint32_t scope_sweeps;
int scope_newest(uint32_t *out, int n) { return 0; }
int scope_use_ssif(int n) { return 0; }

/* The on-screen note (app/menu_ui.c; weak in dsp_cmd.c, so BOOT.BIN links
 * without it). rxcheck calls it when the DSP has stopped answering. */
static char last_note[120];
static int notes;
void menu_ui_note_ask(const char *text)
{
    notes++;
    for (int i = 0; i < (int)sizeof last_note - 1 && text[i]; i++)
        last_note[i] = text[i], last_note[i + 1] = 0;
    if (!text[0])
        last_note[0] = 0;
}

/* The watchdog feed stands in for the radio task running alongside rxcheck:
 * while sim_alive is set, each call polls the DSP once, files a status word
 * and moves the S-meter (as a real receiving radio would). Off: nothing
 * changes, as a dead receiver. dsp_cmd.c calls it in its wait loops. */
static int sim_alive;
void watchdog_feed(void)
{
    if (!sim_alive)
        return;
    radio_link.polls++;
    radio_words[radio_words_n % RADIO_WORDS] = 0x1A000000u + radio_words_n;
    radio_words_n++;
    radio.smeter = 0x100 + (int)(radio_words_n % 6) * 8;    /* varies: moving */
}

/* ------------------------------------------------------------- the test */

int main(void)
{
    /* "tx": the read-out, from argc alone (argv NULL: never read) */
    host_text_clear();
    CHECK_EQ(cmd_tx(0, NULL), CMD_OK);
    CHECK(host_text_has("receiving, power 50%"));
    CHECK(host_text_has("SWR -- (no calibration on this band)"));
    CHECK(host_text_has("sub readings before:"));
    CHECK(!host_text_has("reference trim"));        /* not "tx ref" */
    CHECK_EQ(ref_trims, 0);
    CHECK_EQ(radio_want_tx, 0);                     /* nothing asked */

    /* "tx ref": the trim, then the read-out, as before */
    {
        char w0[] = "ref", *argv[] = { w0, NULL };

        host_text_clear();
        CHECK_EQ(cmd_tx(1, argv), CMD_OK);
        CHECK(host_text_has("reference trim 123 of 1ff"));
        CHECK(host_text_has("receiving, power 50%"));
        CHECK_EQ(ref_trims, 0);
    }

    /* "tx ref 1a0": the trim set */
    {
        char w0[] = "ref", w1[] = "1a0", *argv[] = { w0, w1, NULL };

        host_text_clear();
        CHECK_EQ(cmd_tx(2, argv), CMD_OK);
        CHECK(host_text_has("reference trim 1a0 of 1ff"));
        CHECK_EQ(ref_trims, 1);
    }
    /* "fpga stock" with no console trial: refused, the menu's way named,
     * nothing reloaded (a live switch froze the receiver, 2026-12-21) */
    {
        char w0[] = "stock", *argv[] = { w0, NULL };

        radio_fpga_ours = 1;
        radio_hold = 0;
        radio_held = 0;
        host_text_clear();
        CHECK_EQ(cmd_fpga(1, argv), CMD_OK);
        CHECK(host_text_has("SET > Function > FPGA, then restart"));
        CHECK_EQ(stock_loads, 0);
        CHECK_EQ(radio_hold, 0);
        CHECK_EQ(radio_fpga_ours, 1);

        /* a trial whose receiver never let go of the link: refused too */
        fpga_trial = 1;
        host_text_clear();
        CHECK_EQ(cmd_fpga(1, argv), CMD_OK);
        CHECK(host_text_has("did not let go of the DSP link"));
        CHECK_EQ(stock_loads, 0);
        CHECK_EQ(radio_hold, 0);
        CHECK_EQ(fpga_trial, 1);

        /* a trial with the link let go: stock's FPGA back, the trial over */
        radio_held = 1;
        host_text_clear();
        CHECK_EQ(cmd_fpga(1, argv), CMD_OK);
        CHECK_EQ(stock_loads, 1);
        CHECK_EQ(radio_fpga_ours, 0);
        CHECK_EQ(fpga_trial, 0);
        CHECK_EQ(radio_hold, 0);
        radio_held = 0;
    }
    /* "dsp fpga": stock's FPGA from the flash under a running radio. As
     * "fpga try": the receiver off the link, our formats and every trust
     * off before the load, no key-up until "fpga stock" or a restart */
    for (int k = 0; k < 8; k++) {
        char w0[] = "fpga", w1[] = "sharc", w2[] = "stock", up[] = "up", *argv[] = { w0, NULL };

        if (k & 4)                      /* "dsp up": the same, then the SHARC */
            argv[0] = up, pins_resets = 0;
        radio_fpga_ours = 1;
        guard_fpga = 0;                 /* the release's design runs */
        fpga_trial = 0;
        configs = 0;
        config_e = (k & 3) == 1 ? -1 : 0;
        radio_hold = 0;
        radio_held = (k & 3) != 3;
        radio.rx = 1;
        radio_tx.on = (k & 3) == 2;
        host_text_clear();
        CHECK_EQ(cmd_dsp(1, argv), CMD_OK);
        radio_tx.on = 0;
        if ((k & 3) >= 2) {             /* on the air; the receiver never let go: nothing touched */
            CHECK(host_text_has("refused"));
            CHECK_EQ(configs, 0);
            if (k & 4)
                CHECK_EQ(pins_resets, 0);       /* the SHARC runs on */
            CHECK_EQ(radio_fpga_ours, 1);
            CHECK_EQ(guard_fpga, 0);
            CHECK_EQ(radio_hold, 0);
            CHECK_EQ(fpga_trial, 0);
            continue;
        }
        CHECK_EQ(configs, 1);
        CHECK_EQ(at_config[0], 0);
        CHECK_EQ(at_config[1], 1);
        CHECK_EQ(at_config[2], 1);
        CHECK_EQ(radio_fpga_ours, 0);
        CHECK_EQ(guard_fpga, 1);
        CHECK_EQ(radio_hold, 1);
        CHECK(host_text_has("fpga stock"));
        argv[0] = w1;                   /* "fpga sharc" is for ours: not on stock's */
        CHECK_EQ(cmd_fpga(1, argv), CMD_OK);
        CHECK_EQ(radio_fpga_ours, 0);
        CHECK_EQ(radio_hold, 1);
        argv[0] = w2;
        stock_loads = 0;
        CHECK_EQ(cmd_fpga(1, argv), CMD_OK);
        CHECK_EQ(stock_loads, 1);
        CHECK_EQ(radio_hold, 0);
        CHECK_EQ(guard_fpga, 0);
        CHECK_EQ(radio_fpga_ours, 0);
    }
    /* the receiver not running (BOOT.BIN, a step by step start): loaded, and the hold as it was */
    {
        char w0[] = "fpga", *argv[] = { w0, NULL };

        radio.rx = 0;
        radio_held = radio_hold = fpga_trial = configs = 0;
        radio_fpga_ours = 1;
        CHECK_EQ(cmd_dsp(1, argv), CMD_OK);
        CHECK_EQ(configs, 1);
        CHECK_EQ(radio_hold, 0);
        CHECK_EQ(radio_fpga_ours, 0);
    }
    /* "tx sub R V": the sub-CPU's frequency registers 3..10 are refused
     * even where raw writes are allowed (a frequency must go through
     * radio_can_tune: cellular never); the others go through as before */
    raw_allowed = 1;
    for (int reg = 0; reg <= 21; reg++) {
        char w0[] = "sub", w1[4], w2[] = "1", *argv[] = { w0, w1, w2, NULL };

        w1[0] = (char)('0' + reg / 10);
        w1[1] = (char)('0' + reg % 10);
        w1[2] = 0;
        radio_sub_reg = -1;
        radio_sub_val = 0;
        host_text_clear();
        CHECK_EQ(cmd_tx(3, argv), CMD_OK);
        if (reg >= 3 && reg <= 10) {
            CHECK_EQ(radio_sub_reg, -1);    /* nothing to the sub-CPU */
            CHECK(host_text_has("refused"));
        } else {
            CHECK_EQ(radio_sub_reg, reg);   /* handed to the radio task */
            CHECK_EQ(radio_sub_val, 1);
        }
    }
    raw_allowed = 0;
    radio_sub_reg = -1;
    {   /* refused: tx_guard's own reason, whatever it is */
        char w0[] = "sub", w1[] = "12", w2[] = "1", *argv[] = { w0, w1, w2, NULL };

        host_text_clear();
        CHECK_EQ(cmd_tx(3, argv), CMD_OK);
        CHECK_EQ(radio_sub_reg, -1);
        CHECK(host_text_has("refused; nobody touched the radio"));
    }

    /* "dsp pins": shows the pin levels only, never resets the SHARC */
    {
        char w0[] = "pins", *argv[] = { w0, NULL };

        pins_resets = 0;
        host_text_clear();
        CHECK_EQ(cmd_dsp(1, argv), CMD_OK);
        CHECK_EQ(pins_resets, 0);               /* the SHARC was left alone */
        CHECK(host_text_has("nSTATUS"));         /* the pin read-out */
    }
    /* "dsp pins-reset": the old reset-then-show step */
    {
        char w0[] = "pins-reset", *argv[] = { w0, NULL };

        pins_resets = 0;
        host_text_clear();
        CHECK_EQ(cmd_dsp(1, argv), CMD_OK);
        CHECK_EQ(pins_resets, 1);               /* step 1 ran: SHARC in reset */
        CHECK(host_text_has("nSTATUS"));
    }

    /* "rxcheck": receive is not set up */
    {
        char w0[] = "rxcheck", *argv[] = { w0, NULL };

        radio.rx = 0;
        notes = 0;
        host_text_clear();
        CHECK_EQ(cmd_rxcheck(1, argv), CMD_OK);
        CHECK(host_text_has("the receiver is not set up"));
        CHECK_EQ(notes, 0);                     /* no on-screen note for this */
    }
    /* "rxcheck": the receiver is alive, the DSP answering, the S-meter moving */
    {
        char w0[] = "rxcheck", *argv[] = { w0, NULL };

        radio.rx = 1;
        radio.smeter = 0x100;
        radio_words_n = 0;
        radio_link.polls = radio_link.silent = 0;
        sim_alive = 1;
        notes = 0;
        host_text_clear();
        CHECK_EQ(cmd_rxcheck(1, argv), CMD_OK);
        CHECK(host_text_has("the DSP is answering"));
        CHECK(host_text_has("the S-meter is moving"));
        CHECK(host_text_has("status words"));
        CHECK_EQ(notes, 0);                     /* all well: no on-screen note */
    }
    /* "rxcheck": the receiver set up but the DSP has stopped answering;
     * the S-meter is steady and an on-screen note is shown */
    {
        char w0[] = "rxcheck", *argv[] = { w0, NULL };

        radio.rx = 1;
        radio.smeter = 0x0a0;
        radio_words_n = 0;
        radio_link.polls = radio_link.silent = 0;
        sim_alive = 0;                          /* nothing moves */
        notes = 0;
        last_note[0] = 0;
        host_text_clear();
        CHECK_EQ(cmd_rxcheck(1, argv), CMD_OK);
        CHECK(host_text_has("the DSP is NOT answering"));
        CHECK(host_text_has("the S-meter is steady"));
        CHECK_EQ(notes, 1);                     /* the on-screen note fired once */
        CHECK(last_note[0] != 0);               /* with some text */
    }

    /* "tx temp": the reading, and a made-up one (tx_guard decides) */
    {
        char w0[] = "temp", w1[] = "600", w2[] = "off", w3[] = "1024", w4[] = "x", w5[] = "-3", *a[3] = { w0, NULL, NULL };

        host_text_clear();
        CHECK_EQ(cmd_tx(1, a), CMD_OK);
        CHECK_EQ(forced, -2);
        CHECK(host_text_has("PA temperature: 92 counts, 40 ms old: ok"));
        CHECK(host_text_has("power source: DC; supply 12.57 V (VDL 645)"));
        CHECK(host_text_has("ceiling now: 100% RF POWER, by: Max TX Power (Max TX Power: DC 100%, battery 50%)"));
        CHECK(!host_text_has("TEST"));
        a[1] = w1;
        CHECK_EQ(cmd_tx(2, a), CMD_OK);
        CHECK_EQ(forced, 600);
        therm.forced = 600;
        a[1] = w3;
        CHECK_EQ(cmd_tx(2, a), CMD_USAGE);
        a[1] = w4;
        CHECK_EQ(cmd_tx(2, a), CMD_USAGE);
        a[1] = w5;
        CHECK_EQ(cmd_tx(2, a), CMD_USAGE);
        CHECK_EQ(forced, 600);
        host_text_clear();
        a[0] = (char[]){ "guard" };
        a[1] = NULL;
        CHECK_EQ(cmd_tx(1, a), CMD_OK);
        CHECK(host_text_has("TEST: \"tx temp 600\""));
        CHECK(host_text_has("TX Delay, ms: HF 0, 50 10, 70 15, 144 20, 430 25"));
        a[0] = w0;
        a[1] = w2;
        CHECK_EQ(cmd_tx(2, a), CMD_OK);
        CHECK_EQ(forced, -1);
        /* "tx volt", the same for a supply too high */
        {
            char v0[] = "volt", v1[] = "821", v2[] = "off", v3[] = "1024", v4[] = "x", *v[2] = { v0, NULL };

            host_text_clear();
            CHECK_EQ(cmd_tx(1, v), CMD_OK);
            CHECK_EQ(volt, -2);
            CHECK(host_text_has("supply too high: from 15.99 V (VDL 821), back under 15.61 V"));
            CHECK(!host_text_has("tx volt"));
            v[1] = v3;
            CHECK_EQ(cmd_tx(2, v), CMD_USAGE);
            v[1] = v4;
            CHECK_EQ(cmd_tx(2, v), CMD_USAGE);
            CHECK_EQ(volt, -2);
            v[1] = v1;
            CHECK_EQ(cmd_tx(2, v), CMD_OK);
            CHECK_EQ(volt, 821);
            sup.forced = 821, sup.high = 1;
            host_text_clear();
            CHECK_EQ(cmd_tx(1, v), CMD_OK);
            CHECK(host_text_has("a reading too high: the drive at MIN"));
            CHECK(host_text_has("TEST: \"tx volt 821\""));
            sup.high = 3;
            host_text_clear();
            CHECK_EQ(cmd_tx(1, v), CMD_OK);
            CHECK(host_text_has("TOO HIGH to transmit"));
            sup.wait = 1;               /* the start's "no sample yet" is not a voltage */
            host_text_clear();
            CHECK_EQ(cmd_tx(1, v), CMD_OK);
            CHECK(host_text_has("not read yet since the start: no transmit"));
            CHECK(!host_text_has("TOO HIGH"));
            sup.wait = 0;
            v[1] = v2;
            CHECK_EQ(cmd_tx(2, v), CMD_OK);
            CHECK_EQ(volt, -1);
            sup.forced = -1, sup.high = 0;
        }
        /* the charger silent, the thresholds not read, too low: said */
        sup.power = -1, sup.cal = 0, sup.none = 1;
        host_text_clear();
        a[0] = (char[]){ "st" };
        a[1] = NULL;
        CHECK_EQ(cmd_tx(1, a), CMD_OK);
        CHECK(host_text_has("the charger does not answer"));
        CHECK(host_text_has("TOO LOW to transmit"));
        CHECK(host_text_has("5 W at most"));
    }
    return check_done("test_tx_cmd");
}
