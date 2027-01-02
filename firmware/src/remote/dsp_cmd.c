/* "dsp": bringing up the main DSP by hand, one step at a time (drivers/dsp.c).
 *   dsp pins          show the FPGA and SHARC pin levels (reads only; nothing changes)
 *   dsp pins-reset    set up the pins and RSPI3 (puts the SHARC in reset), then show them
 *   dsp fpga          configure the FPGA from the image flash
 *   dsp boot          boot the SHARC
 *   dsp ver           the six version words
 *   dsp w WORD...     words to the SHARC (hex), with what came back
 *   dsp st            read what the SHARC has (while P7_6 is high)
 *   dsp load [clear]  how busy our SHARC program's loop is (drivers/dsp_load.h)
 *   dsp tr            P7_6/P7_7 during the last load, with the bytes sent
 *   dsp fast [SPBR]   RSPI3's divider for the image after the kernel
 *   dsp up            pins, fpga, boot, ver
 *   dsp id, dsp rd ADDR   the image flash's ID, 16 bytes at ADDR */
#define LOG_TAG "tx"
#include "board.h"
#include "bt.h"
#include "bt_frames.h"
#include "gps.h"
#include "dsp.h"
#include "dsp_load.h"
#include "fpga_test.h"
#include "lib.h"
#include "pins.h"
#include "radio.h"
#include "rf.h"
#include "remote.h"
#include "scope_rx.h"
#include "settings.h"
#include "play_tx.h"
#include "sublink.h"
#include "tx_guard.h"
#include "watchdog.h"
#include "sd_paths.h"
#include "log.h"

/* the FreeRTOS programs' (rtos/watchdog.c); BOOT.BIN has none */
void watchdog_feed(void) __attribute__((weak));

/* app/dsp_files.c, in the app only (for "dsp img") */
void dsp_files_wait(uint32_t ms, const struct dsp_image **fpga, const struct dsp_image **prog)
    __attribute__((weak));
const struct dsp_image *dsp_files_fpga(const char *name) __attribute__((weak));

/* app/bt_cmd.c, in the app only: the Bluetooth search and pairing
 * (BOOT.BIN starts no BT task) */
int bt_cmd_more(int argc, char **argv) __attribute__((weak));
/* the clock chip's lines of "gps" (app/utc_clock.c): APP.BIN only */
void gps_cmd_clock(void) __attribute__((weak));

/* rtos/settings.c, in the app only (for "tx region": BOOT.BIN has none) */
void settings_get(struct settings *s) __attribute__((weak));
void settings_set(const struct settings *s) __attribute__((weak));

/* app/menu_ui.c, in the app only: a one-line note on the screen. BOOT.BIN
 * has no menu, so this is weak and called only when it is there. */
void menu_ui_note_ask(const char *text) __attribute__((weak));

static void show_pins(void)
{
    uint16_t p2 = PPR(2), p7 = PPR(7);

    say("nSTATUS %d CONF_DONE %d  RESET %d HSK0 %d HSK1 %d\n",
        p2 >> 3 & 1, p2 >> 7 & 1, p7 >> 5 & 1, p7 >> 6 & 1, p7 >> 7 & 1);
}

/* an FPGA design of the console's: 0 none, 1 ours, from "fpga try", 2
 * stock's, from "dsp fpga"; until "fpga stock" */
static int fpga_trial;

/* "dsp fpga", "dsp up": stock's design from the image flash. As "fpga
 * try": the receiver lets go of the DSP link first (0, refused, while
 * transmitting), and what was trusted of the design before, our formats and
 * any transmit on it, ends before the load. */
static int stock_was_held;

static int fpga_begin(const char *what)
{
    stock_was_held = radio_hold;
    radio_hold = 1;
    for (int i = 0; i < 100 && !radio_held; i++)
        delay_ms(10);
    if (radio_tx.on || (!radio_held && radio.rx)) {
        radio_hold = stock_was_held;
        say("dsp %s: refused%s\n", what, radio_tx.on ? " while transmitting" :
            ", the receiver did not let go of the DSP link");
        return 0;
    }
    radio_fpga_ours = 0;
    tx_guard_test_fpga(1);
    return 1;
}

/* The load. The SHARC and the radio are not started on it: held, nothing
 * keys, until "fpga stock" or a restart. */
static int fpga(void)
{
    uint32_t n;
    int e = dsp_fpga_config(&n, 0);

    say("fpga: %s, %lu bytes, %lu not FF; from %lu:", dsp_error(e), (unsigned long)n,
        (unsigned long)dsp_fpga_data, (unsigned long)dsp_fpga_head_at);
    for (int i = 0; i < 16; i++)
        say(" %02x", dsp_fpga_head[i]);
    say("\n");
    if (radio_held) {
        fpga_trial = 2;
        say("the receiver is stopped: \"fpga stock\" or \"restart\" starts it again\n");
    } else {                            /* no receiver was running: a start step by step */
        radio_hold = stock_was_held;
        if (e == DSP_OK)
            tx_guard_test_fpga(0);
    }
    return e;
}

/* P7_6/P7_7 as they changed during the last load, with the bytes sent */
static void show_trace(void)
{
    for (int i = 0; i < dsp_trace_n; i++)
        say("  %8lu us %7lu B  %s RESET %d HSK0 %d HSK1 %d\n",
            (unsigned long)dsp_trace[i].us, (unsigned long)dsp_trace[i].bytes,
            dsp_trace[i].pins & 16 ? "run " : "load",
            dsp_trace[i].pins & 1, dsp_trace[i].pins >> 1 & 1, dsp_trace[i].pins >> 2 & 1);
}

static int boot(void)
{
    struct dsp_boot_report r;
    int e = dsp_boot(&r, 0);

    say("boot: %s, %lu bytes, %lu waits, %lu ms\n", dsp_error(e),
        (unsigned long)r.bytes, (unsigned long)r.waits, (unsigned long)r.ms);
    show_trace();
    return e;
}

static void versions(void)
{
    static const int order[] = { 2, 3, 0, 1, 4, 5 };

    for (int i = 0; i < 6; i++)
        say("E000000%d -> %08lx\n", order[i], (unsigned long)dsp_version(order[i]));
}

static void status(void)
{
    if (!dsp_has_data()) {
        say("nothing (P7_6 low)\n");
        return;
    }
    say("80000000 -> %08lx\n", (unsigned long)dsp_word(0x80000000u));
    for (int i = 0; i < 16; i++) {
        uint32_t w = dsp_word(0xFFFFFFFFu);

        say("%08lx\n", (unsigned long)w);
        if (w == 0x10000000u || !dsp_has_data())
            break;
    }
}

/* One of our SHARC program's load numbers (DB000026, DB000027): asked
 * with its debug word, its answer looked for in the status words the radio
 * task files (radio_words) for up to 200 ms. -1: none came. */
static long load_answer(int which)
{
    unsigned seen = radio_words_n;

    dsp_word(dsp_load_ask(which));
    for (int i = 0; i < 40; i++) {
        while (seen != radio_words_n) {
            long v = dsp_load_answer(radio_words[seen++ % RADIO_WORDS], which);

            if (v >= 0)
                return v;
        }
        delay_ms(5);
    }
    return -1;
}

/* "dsp load": how busy our SHARC program's 48 kHz loop is (src/dsp/main.c
 * load_avg, load_max). Its answers come in place of the S-meter for a
 * poll or two; DB0001F1 then gives the S-meter back at once (as
 * radio.c's codec report). "dsp load clear": DB0001F0 first, which clears
 * the most (and the loop's other maxima, DB000020 and DB000021). Only
 * debug words go out: nothing that could key the transmitter. */
static void load(int clear)
{
    char line[220];
    long avg, most;

    if (!dsp_from_sd || !radio.rx) {
        say("load: our SHARC program (DSPPROG.BIN) is not running\n");
        return;
    }
    if (clear) {
        dsp_word(0xDB0001F0u);
        delay_ms(5);
    }
    avg = load_answer(DSP_LOAD_AVG);
    most = load_answer(DSP_LOAD_MAX);
    dsp_word(0xDB0001F1u);
    dsp_load_text(avg, most, line, sizeof line);
    say("%s\n", line);
}

/* "tx sub": the sub-CPU's registers 3..10 hold the frequency (6..10 its
 * BCD Hz, radio_sub_apply; 3..5 next to it, not known): never by hand */
#define SUB_FREQ_REG_FIRST 3
#define SUB_FREQ_REG_LAST 10

/* raw words to the hardware that could key the transmitter ("dsp w",
 * "dac", "f40", "f24", "tx sub", "tx subcmd"): the USB console, with SET >
 * Function > Transmit ON (tx_guard_raw_ok) */
static int raw_hw_ok(const char *what)
{
    if (tx_guard_raw_ok(remote_local()))
        return 1;
    say("%s: refused; %s\n", what, tx_guard_raw_why(remote_local()));
    return 0;
}

int cmd_dsp(int argc, char **argv)
{
    const char *c = argv[0];

    if (same_text(c, "pins")) {
        show_pins();                    /* reads the pin levels only; the SHARC is left as it is */
    } else if (same_text(c, "pins-reset")) {
        dsp_pins();                     /* step 1: pins and RSPI3; this puts the SHARC back into reset */
        show_pins();
    } else if (same_text(c, "fpga")) {
        if (!fpga_begin("fpga"))
            return CMD_OK;
        fpga();
        show_pins();
    } else if (same_text(c, "boot")) {
        int ok = 1;                     /* boot [SPBR [GAP_US]]: experiments */

        if (argc > 1)
            dsp_boot_spbr = parse_number(argv[1], 10, &ok);
        if (argc > 2)
            dsp_boot_gap_us = parse_number(argv[2], 10, &ok);
        if (!ok)
            return CMD_USAGE;
        boot();
        show_pins();
    } else if (same_text(c, "ver")) {
        say("at start-up:");
        for (int k = 0; k < 6; k++)
            say(" %08lx", (unsigned long)dsp_status.ver[k]);
        say("\n");
        versions();
    } else if (same_text(c, "st")) {
        status();
    } else if (same_text(c, "load")) {
        if (argc > 2 || (argc == 2 && !same_text(argv[1], "clear")))
            return CMD_USAGE;
        load(argc == 2);
    } else if (same_text(c, "fast")) {
        int ok = 1;                     /* fast [SPBR]: the next loads' */

        if (argc > 1)
            dsp_fast_spbr = parse_number(argv[1], 10, &ok);
        if (!ok)
            return CMD_USAGE;
        say("fast load: SPBR %d\n", dsp_fast_spbr);
    } else if (same_text(c, "tr")) {
        show_trace();                   /* the last load's, a mode change's too */
    } else if (same_text(c, "w") && argc > 1) {
        if (!raw_hw_ok("dsp w"))
            return CMD_OK;
        for (int i = 1; i < argc; i++) {
            int ok;
            uint32_t w = parse_number(argv[i], 16, &ok);

            if (!ok)
                return CMD_USAGE;
            say("%08lx -> %08lx\n", (unsigned long)w, (unsigned long)dsp_word(w));
        }
    } else if (same_text(c, "bb") && argc > 2) {
        /* bb N BYTE...: as fl, by GPIO; prints every P4 pin's bytes */
        static uint8_t pins[16][4];
        uint8_t cmd[8];
        uint16_t idle, sel;
        int ok = 1, ncmd = 0, n = parse_number(argv[1], 10, &ok);

        if (!ok || n < 1 || n > 4 || argc - 2 > 8)
            return CMD_USAGE;
        for (int i = 2; i < argc; i++) {
            cmd[ncmd++] = parse_number(argv[i], 16, &ok);
            if (!ok)
                return CMD_USAGE;
        }
        dsp_flash_bb(cmd, ncmd, n, pins, &idle, &sel);
        say("PPR4 idle %04x, selected %04x\n", idle, sel);
        for (int p = 0; p < 16; p++) {
            say("P4_%d:", p);
            for (int i = 0; i < n; i++)
                say(" %02x", pins[p][i]);
            say(p % 4 == 3 ? "\n" : "   ");
        }
    } else if (same_text(c, "fl") && argc > 2) {
        /* fl N BYTE...: send the bytes to the image flash, read N back */
        uint8_t cmd[8], buf[16];
        int ok = 1, ncmd = 0, n = parse_number(argv[1], 10, &ok);

        if (!ok || n > 16 || argc - 2 > 8)
            return CMD_USAGE;
        for (int i = 2; i < argc; i++) {
            cmd[ncmd++] = parse_number(argv[i], 16, &ok);
            if (!ok)
                return CMD_USAGE;
        }
        say("%s:", dsp_error(dsp_flash(cmd, ncmd, buf, n)));
        for (int i = 0; i < n; i++)
            say(" %02x", buf[i]);
        say("\n");
    } else if (same_text(c, "id") || (same_text(c, "rd") && argc > 1)) {
        uint8_t cmd[4] = { 0x9F }, buf[16];
        int ok = 1, ncmd = 1, n = 3;

        if (same_text(c, "rd")) {
            uint32_t a = parse_number(argv[1], 16, &ok);

            if (!ok)
                return CMD_USAGE;
            cmd[0] = 0x03, cmd[1] = a >> 16, cmd[2] = a >> 8, cmd[3] = a;
            ncmd = 4, n = 16;
        }
        say("%s:", dsp_error(dsp_flash(cmd, ncmd, buf, n)));
        for (int i = 0; i < n; i++)
            say(" %02x", buf[i]);
        say("\n");
    } else if (same_text(c, "dac") && argc == 4) {
        /* dac 1|2 CH VALUE: one DAC channel on the port-6 chain (drivers/rf.c) */
        int ok = 1, d = parse_number(argv[1], 10, &ok), ch = parse_number(argv[2], 10, &ok);
        int v = parse_number(argv[3], 16, &ok);

        if (!ok || d < 1 || d > 2 || ch < 0 || ch > 14)
            return CMD_USAGE;
        if (!raw_hw_ok("dsp dac"))
            return CMD_OK;
        rf_dac(d == 1 ? RF_DAC1 : RF_DAC2, ch, (uint8_t)v);
        say("dac%d ch%d = %02x\n", d, ch, v);
    } else if ((same_text(c, "f40") && argc == 6) || (same_text(c, "f24") && argc == 4)) {
        /* f40 B0..B4, f24 B0..B2: a frame on the port-6 chain */
        uint8_t b[5];
        int ok = 1;

        for (int i = 1; i < argc; i++)
            b[i - 1] = parse_number(argv[i], 16, &ok);
        if (!ok)
            return CMD_USAGE;
        if (!raw_hw_ok(argc == 6 ? "dsp f40" : "dsp f24"))
            return CMD_OK;
        rf_frame(argc == 6 ? RF_FRAME40 : RF_FRAME24, b);
        say("sent\n");
    } else if (same_text(c, "img")) {
        /* img [OFF [N]]: the SHARC program the app starts with, in RAM (the
         * app's app/dsp_files.c: DSPPROG.BIN; BOOT.BIN has none): its size and
         * CRC-32, then N bytes (default 64) from OFF, to compare with the
         * file that was put on the card */
        const struct dsp_image *f = 0, *p = 0;
        uint32_t off = 0, n = 64;
        int ok = 1;

        if (!dsp_files_wait)
            return CMD_USAGE;
        dsp_files_wait(0, &f, &p);
        if (!p) {
            say("no SHARC program loaded\n");
            return CMD_OK;
        }
        if (argc > 1)
            off = parse_number(argv[1], 16, &ok);
        if (argc > 2)
            n = parse_number(argv[2], 16, &ok);
        if (!ok)
            return CMD_USAGE;
        say("%lu bytes, CRC %08lx\n", (unsigned long)p->size,
            (unsigned long)crc32(p->data, p->size));
        for (uint32_t i = off; i < off + n && i < p->size; i++) {
            if (i == off || i % 16 == 0)
                say("%06lx:", (unsigned long)i);
            say(" %02x", p->data[i]);
            if (i % 16 == 15 || i + 1 == off + n || i + 1 == p->size)
                say("\n");
        }
    } else if (same_text(c, "up")) {
        if (!fpga_begin("up"))
            return CMD_OK;
        dsp_pins();
        show_pins();
        if (fpga() == DSP_OK && boot() == DSP_OK)
            versions();
        show_pins();
    } else {
        return CMD_USAGE;
    }
    return CMD_OK;
}

/* "rxcheck": a receive-only health check. It changes nothing and sends no
 * word to the DSP; it only watches, for about RXCHECK_MS ms, the state the
 * radio task keeps while it receives (drivers/radio.c: the poll counters,
 * the status words it files, the S-meter), then says in plain words whether
 * the DSP is answering, whether its status words are arriving, and whether
 * the S-meter is moving. If the DSP has stopped answering, it also puts a
 * short note on the screen (menu_ui_note_ask, the app only). Nothing here keys
 * the transmitter. */
#define RXCHECK_MS   800
#define RXCHECK_STEP 40

int cmd_rxcheck(int argc, char **argv)
{
    unsigned polls0, silent0, words0;
    unsigned polls_got, silent_got, words_got, answered;
    int smin = -1, smax = -1, reads = 0;

    if (!radio.rx) {
        say("rxcheck: the receiver is not set up (the DSP is not running)\n");
        return CMD_OK;
    }

    polls0 = radio_link.polls;
    silent0 = radio_link.silent;
    words0 = radio_words_n;

    /* watch for a while; the radio task keeps receiving meanwhile. The
     * wait feeds the watchdog, as the other long console loops do. */
    for (int t = 0; t <= RXCHECK_MS; t += RXCHECK_STEP) {
        int s = radio.smeter;

        if (s >= 0) {
            if (smin < 0 || s < smin)
                smin = s;
            if (smax < 0 || s > smax)
                smax = s;
            reads++;
        }
        if (watchdog_feed)
            watchdog_feed();
        delay_ms(RXCHECK_STEP);
    }

    polls_got = radio_link.polls - polls0;
    silent_got = radio_link.silent - silent0;
    words_got = radio_words_n - words0;
    answered = polls_got >= silent_got ? polls_got - silent_got : 0;

    say("rxcheck: %lu polls in ~%d ms, %lu answered, %lu with no reply; %lu status words\n",
        (unsigned long)polls_got, RXCHECK_MS, (unsigned long)answered,
        (unsigned long)silent_got, (unsigned long)words_got);

    if (words_got > 0 || answered > 0) {
        say("the DSP is answering\n");
    } else {
        say("the DSP is NOT answering: no status words in ~%d ms (receive is dead)\n", RXCHECK_MS);
        if (menu_ui_note_ask)
            menu_ui_note_ask("DSP not answering: receive is dead");
    }

    if (reads == 0)
        say("the S-meter has no reading yet\n");
    else if (smax > smin)
        say("the S-meter is moving (%03x..%03x)\n", smin, smax);
    else
        say("the S-meter is steady at %03x (a quiet band, or the receiver is stuck)\n", smin);

    return CMD_OK;
}

/* the PA's temperature, the power source and the ceiling now, with why
 * (drivers/tx_guard.h); for "tx guard", "tx st", "tx temp" and "tx volt" */
static void readings_state(void)
{
    static const char *const power[] = { "battery", "USB", "DC" };
    struct tx_guard_thermal t;
    struct tx_guard_supply s;

    tx_guard_thermal(&t);
    tx_guard_supply(&s);
    say("PA temperature: %d counts, %lu ms old: %s (531 power down, 598 off, back under 371)\n", t.counts,
        (unsigned long)t.age_ms, tx_guard_thermal_text());
    if (t.forced >= 0)
        say("  TEST: \"tx temp %d\" in force where it is the hotter; the sensor reads %d; \"tx temp off\" or a restart ends it\n",
            t.forced, t.real);
    say("power source: %s; supply %d.%02d V (VDL %d)%s\n",
        s.power >= 0 && s.power <= 2 ? power[s.power] : "not known (the charger does not answer)",
        s.vdl_mv < 0 ? 0 : s.vdl_mv / 1000, s.vdl_mv < 0 ? 0 : s.vdl_mv % 1000 / 10, s.vdl,
        s.none ? ", TOO LOW to transmit" : s.wait ? ", not read yet since the start: no transmit" : s.high >= TX_GUARD_HIGH_N ? ", TOO HIGH to transmit"
        : s.high ? ", a reading too high: the drive at MIN" : "");
    say("supply too high: from %d.%02d V (VDL %d), back under %d.%02d V\n", tx_guard_vdl_mv(TX_GUARD_VDL_HIGH) / 1000,
        tx_guard_vdl_mv(TX_GUARD_VDL_HIGH) % 1000 / 10, TX_GUARD_VDL_HIGH, tx_guard_vdl_mv(TX_GUARD_VDL_HIGH_BACK) / 1000,
        tx_guard_vdl_mv(TX_GUARD_VDL_HIGH_BACK) % 1000 / 10);
    if (s.forced >= 0)
        say("  TEST: \"tx volt %d\" in force for \"too high\" where it is the higher; \"tx volt off\" or a restart ends it\n", s.forced);
    if (s.cal)
        say("supply limits (the radio's own): full power from %d.%d V, 5 W at %d.%d..%d.%d V, none at %d.%d V\n",
            tx_guard_vdl_mv(s.th[0]) / 1000, tx_guard_vdl_mv(s.th[0]) % 1000 / 100,
            tx_guard_vdl_mv(s.th[2]) / 1000, tx_guard_vdl_mv(s.th[2]) % 1000 / 100,
            tx_guard_vdl_mv(s.th[1]) / 1000, tx_guard_vdl_mv(s.th[1]) % 1000 / 100,
            tx_guard_vdl_mv(s.th[3]) / 1000, tx_guard_vdl_mv(s.th[3]) % 1000 / 100);
    else
        say("supply limits: not read from the radio's EEPROM, or not plausible: 5 W at most\n");
    say("ceiling now: %d%% RF POWER, by: %s (Max TX Power: DC %d%%, battery %d%%)\n", tx_guard_ceiling(),
        tx_guard_ceiling_text(), tx_guard_max_power(), tx_guard_max_power_batt());
}

/* the 630 m bench check, for "tx guard" and "tx bench630m" */
static void bench630m_state(void)
{
    int pct = tx_guard_bench630m_on();

    if (pct)
        say("630 m bench check: ON, 630 m goes up to %d %%, a dummy load only (docs/TX_630M.md)\n", pct);
    else
        say("630 m bench check: off, 630 m at most %d %% (docs/TX_630M.md)\n", TX_GUARD_630M_PCT);
}

/* the 60 m bench check, for "tx guard" and "tx bench60m" */
static void bench60m_state(void)
{
    int pct = tx_guard_bench60m_on();

    if (pct)
        say("60 m bench check: ON, at most %d %% on every band, the operator's own keying, a dummy load only (docs/TX_60M.md)\n", pct);
    else
        say("60 m bench check: off (docs/TX_60M.md)\n");
}

/* "tx guard": the safeguards' state (drivers/tx_guard.h) */
static void guard_state(void)
{
    say("transmit: %s (SET > Function > Transmit); Max TX Power %d%%, build cap %d%%: ceiling %d%% RF POWER\n",
        tx_guard_enabled() ? "ON" : "OFF", tx_guard_max_power(), TX_GUARD_POWER_MAX_PCT, tx_guard_ceiling());
    say("hotspot: its own ceiling %d%% RF POWER (DV GW > SETUP > LINKS > TX POWER)\n", tx_guard_hotspot_power());
    say("guard: latched %s; drive %s; ceiling %d%% RF POWER; expert %s; PTT lock %s; TOT %d min; plan %s; region hold %s\n",
        tx_guard_latched() == TXG_OK ? "no" : tx_guard_why_text(tx_guard_latched()),
        tx_guard_folded() ? "folded back to MIN" : "normal", tx_guard_ceiling(),
        tx_guard_expert() ? "on" : "off", tx_guard_ptt_lock() ? "on" : "off", tx_guard_tot_min(),
        tx_guard_region_name(tx_guard_region()),
        tx_guard_held() == TXG_HOLD_NONE ? "no" : tx_guard_held() == TXG_HOLD_WAIT ? "waiting" : "until power-off");
    say("TX Delay, ms: HF %d, 50 %d, 70 %d, 144 %d, 430 %d (0 OFF; SET > Function)\n",
        tx_guard_delay_ms_of(tx_guard_delay_step(TXG_DLY_HF)), tx_guard_delay_ms_of(tx_guard_delay_step(TXG_DLY_50)),
        tx_guard_delay_ms_of(tx_guard_delay_step(TXG_DLY_70)), tx_guard_delay_ms_of(tx_guard_delay_step(TXG_DLY_144)),
        tx_guard_delay_ms_of(tx_guard_delay_step(TXG_DLY_430)));
    say("test FPGA: %s\n", tx_guard_test_fpga_state() == TXG_FPGA_STOCK ? "no (stock's)"
        : tx_guard_test_fpga_state() == TXG_FPGA_RELEASE ? "no (Open705's, the release's design)"
        : tx_guard_test_fpga_state() == TXG_FPGA_ALLOWED ? "running, transmit allowed on the screen"
        : "running, transmit refused (SET > Function > TX on Test FPGA)");
    say("automatic TX: no touch needed (docs/TX_WATCHDOG.md)\n");
    say("4 m bench check: %s (docs/TX_4M.md)\n", tx_guard_bench4m_on() ? "ON, at most 1 %, the operator's own keying" : "off");
    bench60m_state();
    bench630m_state();
    readings_state();
}

/* raw drive and bias: only in expert mode, and only from USB */
static int raw_ok(const char *what)
{
    if (tx_guard_expert() && remote_local())
        return 1;
    say("tx %s: refused; raw values need \"tx expert on\" on the USB console\n", what);
    return 0;
}

/* "fpga try [NAME]|read [MS]|frm [MS]|sharc|check [S]|snap|stock": our own FPGA design on trial
 * (docs/fpga/PLAN.md, drivers/fpga_test.c).
 *   try     the receiver stops, the SHARC is held in reset, and
 *           \IC-705\NAME (FPGATEST.BIN) is configured
 *   read    two read-outs of fpga/rtl/listen.sv, MS ms apart (1000): each
 *           channel's edges, its rate and its level
 *   frm     FRM's rate over MS ms (100, at most 200: interrupts are off),
 *           for fpga/rtl/clocks.sv
 *   sharc   the SHARC booted through the FPGA on trial (fpga/rtl/boot.sv
 *           and later) with the card's program, DSPPROG.BIN, its versions,
 *           then the receiver runs again on what our FPGA sends
 *   check   patterns.sv's SPORT4A as the SHARC passes it on: every frame
 *           for S seconds (2, at most 4), the count one up, the ID right
 *   snap    adc_snap.sv's next burst: 4096 raw ADC samples in hex
 *           (tools/fpga_snap.py draws their spectrum)
 *   stock   stock's FPGA from the image flash, the SHARC, the receiver */
static const char *const listen_ch[] = {        /* fpga/rtl/listen.sv's order */
    "J1", "J2", "N1", "P1", "P2",
    "R3", "T3", "R5", "T5", "R6", "T6", "R7", "T7", "T8",
    "R11", "T11", "R12", "T12", "R13", "T13", "T14", "T15", "T9",
    "N15", "N16", "P16", "R16",
    "FP_CLK", "FP_STB", "FP_TXD",
};
#define LISTEN_ID   FPGA_LINK_ID_LISTEN
#define LISTEN_N    (int)(sizeof listen_ch / sizeof listen_ch[0])

#define PATTERNS_ID FPGA_LINK_ID_PATTERNS         /* fpga/rtl/patterns.sv's SPORT4A slot 1 */

static uint32_t gray_to_bin(uint32_t g)
{
    for (uint32_t s = g >> 1; s; s >>= 1)
        g ^= s;
    return g;
}

static void fpga_read(uint32_t ms)
{
    static uint32_t a[LISTEN_N + 3], b[LISTEN_N + 3];
    uint32_t ta, tb, dt;

    fpga_test_read(a, LISTEN_N + 3, &ta);
    delay_ms(ms);
    fpga_test_read(b, LISTEN_N + 3, &tb);
    if (a[0] != LISTEN_ID || b[0] != LISTEN_ID || b[1] != LISTEN_N) {
        say("not listen.sv: words %08lx %08lx, %08lx %08lx (want %08lx %08x)\n",
            (unsigned long)a[0], (unsigned long)a[1], (unsigned long)b[0], (unsigned long)b[1],
            (unsigned long)LISTEN_ID, LISTEN_N);
        return;
    }
    dt = tb - ta;
    say("listen.sv, %d channels, read %lu.%03lu ms apart\n", LISTEN_N,
        (unsigned long)(dt / TICKS_PER_MS), (unsigned long)(dt % TICKS_PER_MS * 1000 / TICKS_PER_MS));
    say("ch ball         edges           Hz  level\n");
    for (int i = 0; i < LISTEN_N; i++) {
        /* the FPGA counts the channel halved: twice the count */
        uint32_t e = 2 * (gray_to_bin(b[i + 2]) - gray_to_bin(a[i + 2]));
        uint64_t hz = (uint64_t)e * TICKS_PER_SEC / (dt ? dt : 1);

        /* say() has no "%-6s": the name padded by hand */
        say("%2d %s%s %12lu %12lu  %d\n", i, listen_ch[i], "      " + strlen(listen_ch[i]),
            (unsigned long)e, (unsigned long)hz, (int)(b[LISTEN_N + 2] >> i & 1));
    }
}

int cmd_fpga(int argc, char **argv)
{
    const char *c = argv[0];
    int ok = 1;

    if (same_text(c, "try")) {
        const char *name = argc > 1 ? argv[1] : SDP_FPGATEST;
        const struct dsp_image *img;
        uint32_t n;
        int e;

        if (!dsp_files_fpga) {
            say("only in APP.BIN\n");
            return CMD_OK;
        }
        if (!(img = dsp_files_fpga(name))) {
            say("%s: not on the card, or over 512 KiB\n", name);
            return CMD_OK;
        }
        radio_hold = 1;                 /* the dsp task lets go of the link */
        for (int i = 0; i < 100 && !radio_held; i++)
            delay_ms(10);
        if (radio_tx.on) {              /* radio_poll ignores the hold while keyed */
            radio_hold = 0;
            say("fpga try: refused while transmitting\n");
            return CMD_OK;
        }
        if (!radio_held)
            say("(the receiver was not running)\n");
        tx_guard_test_fpga(1);          /* no design that may transmit unasked from here, until "fpga stock" */
        e = fpga_test_config(img, &n);
        fpga_trial = 1;                 /* until "fpga stock", whatever came of it */
        say("%s, %lu bytes: %s; CONF_DONE %d\n", name, (unsigned long)img->size, dsp_error(e),
            !!(PPR(2) & (1u << 7)));
        if (e != DSP_OK)
            say("our FPGA is not configured: \"fpga stock\" brings stock's back\n");
    } else if (same_text(c, "read")) {
        uint32_t ms = argc > 1 ? parse_number(argv[1], 10, &ok) : 1000;

        if (!ok || ms < 10 || ms > 4000)
            return CMD_USAGE;
        if (!radio_hold) {
            say("no FPGA on trial: \"fpga try\" first\n");
            return CMD_OK;
        }
        fpga_read(ms);
    } else if (same_text(c, "frm")) {
        uint32_t ms = argc > 1 ? parse_number(argv[1], 10, &ok) : 100;
        uint32_t n, dt;
        uint64_t mhz;

        if (!ok || ms < 10 || ms > 200)     /* interrupts off meanwhile */
            return CMD_USAGE;
        if (!radio_hold) {
            say("no FPGA on trial: \"fpga try\" first\n");
            return CMD_OK;
        }
        fpga_test_frm(ms, &n, &dt);
        mhz = dt ? (uint64_t)n * TICKS_PER_SEC * 1000 / dt : 0;
        say("FRM: %lu rising edges in %lu ticks: %lu.%03lu Hz\n", (unsigned long)n,
            (unsigned long)dt, (unsigned long)(mhz / 1000), (unsigned long)(mhz % 1000));
    } else if (same_text(c, "sharc")) {
        const struct dsp_image *f = 0, *p = 0;
        int e;

        if (fpga_trial != 1 || !radio_hold) {
            say("no FPGA on trial, or the receiver runs already: \"fpga try\" first\n");
            return CMD_OK;
        }
        if (dsp_files_wait)
            dsp_files_wait(0, &f, &p);  /* DSPPROG.BIN, ours */
        dsp_pins();                     /* P3 back to RSPI3, the SHARC in reset */
        e = dsp_reload(p);
        say("the SHARC%s through our FPGA: %s; versions", p ? " (DSPPROG.BIN)" : "", dsp_error(e));
        for (int k = 0; k < 6; k++)
            say(" %08lx", (unsigned long)dsp_status.ver[k]);
        say("\n");
        if (e == DSP_OK) {              /* the receiver again, on what our FPGA sends */
            /* our FPGA's formats from here on: the SHARC is told (1A), the
             * scope may go wider (rx_scope.sv; the older designs on trial
             * have no scope and send WFM at 48 kHz: not for those) */
            radio_fpga_ours = 1;
            tx_guard_test_fpga(1);      /* transmit refused until allowed on the screen */
            if (radio.hz)
                radio_restart(radio.hz, radio.mode);
            radio_sub_resend();         /* hf_rx.sv tunes from FP_* (fp_freq.sv) */
            radio_hold = 0;
            say("the receiver runs: \"fpga stock\" to go back\n");
        }
    } else if (same_text(c, "check")) {
        /* patterns.sv's SPORT4A, through the SHARC to SSIF5, every word
         * for S seconds (scope_rx.c check_word()) */
        uint32_t s = argc > 1 ? parse_number(argv[1], 10, &ok) : 2;
        uint32_t r0 = scope_stats.restarts;
        struct scope_check *k = &scope_check;

        if (!ok || s < 1 || s > 4)
            return CMD_USAGE;
        if (fpga_trial != 1 || radio_hold || !scope_stats.on) {
            say("no receiver on our FPGA: \"fpga try\", then \"fpga sharc\"\n");
            return CMD_OK;
        }
        scope_use_ssif(5);
        memset(k, 0, sizeof *k);
        k->id = PATTERNS_ID;
        k->id_slot = -1;
        k->on = 1;
        for (uint32_t t = 0; t < s * 100; t++) {
            delay_ms(10);
            if (watchdog_feed)
                watchdog_feed();
        }
        k->on = 0;
        scope_use_ssif(3);
        say("%lu frames checked in %lu s (%lu a second), ID words %lu\n",
            (unsigned long)k->frames, (unsigned long)s, (unsigned long)(k->frames / s),
            (unsigned long)k->ids);
        say("count not one up: %lu; ID slot not %08lx: %lu; DMA restarts: %lu\n",
            (unsigned long)k->bad_count, (unsigned long)PATTERNS_ID, (unsigned long)k->bad_id,
            (unsigned long)(scope_stats.restarts - r0));
        if (k->bad_count)
            say("first: after %lu good frames, want %08lx, got %08lx\n",
                (unsigned long)k->first_at, (unsigned long)k->first_want,
                (unsigned long)k->first_got);
    } else if (same_text(c, "snap")) {
        /* adc_snap.sv's next burst of 4096 raw ADC samples, through the
         * SHARC to SSIF5 (scope_rx.c snap_word()), 16 a line in hex, for
         * tools/fpga_snap.py */
        struct scope_snap *s = &scope_snap;

        if (fpga_trial != 1 || radio_hold || !scope_stats.on) {
            say("no receiver on our FPGA: \"fpga try\", then \"fpga sharc\"\n");
            return CMD_OK;
        }
        scope_use_ssif(5);
        s->state = 1;
        for (int t = 0; t < 300 && s->state != 3; t++) {     /* a burst: 43 ms */
            delay_ms(10);
            if (watchdog_feed)
                watchdog_feed();
        }
        scope_use_ssif(3);
        if (s->state != 3) {
            say("no whole burst in 3 s (%d samples)\n", s->n);
            s->state = 0;
            return CMD_OK;
        }
        s->state = 0;
        say("snap %d\n", SCOPE_SNAP);
        for (int i = 0; i < SCOPE_SNAP; i++)
            say("%04x%s", s->s[i], i % 16 == 15 ? "\n" : " ");
    } else if (same_text(c, "stock")) {
        const struct dsp_image *f = 0, *p = 0;
        int e;

        int was_held = radio_hold;

        /* Only a console trial ("fpga try") is ended here. Switching a
         * running radio from the FPGA it started with froze the receiver
         * (2026-12-21, fixed2: "RSPI transfer timed out"): the start's
         * order (flash, FPGA, SHARC, before any task uses the link) is
         * the menu's way, with a restart. */
        if (!fpga_trial) {
            say("fpga stock: no \"fpga try\" trial to end. To change the FPGA the radio "
                "started with: SET > Function > FPGA, then restart\n");
            return CMD_OK;
        }
        radio_hold = 1;                 /* no key-up meanwhile: radio_poll waits */
        for (int i = 0; i < 100 && !radio_held; i++)
            delay_ms(10);
        if (radio_tx.on) {              /* radio_poll ignores the hold while keyed */
            radio_hold = was_held;
            say("fpga stock: refused while transmitting\n");
            return CMD_OK;
        }
        if (!radio_held) {              /* the dsp task still has the link */
            radio_hold = was_held;
            say("fpga stock: refused, the receiver did not let go of the DSP link\n");
            return CMD_OK;
        }
        if (dsp_files_wait)
            dsp_files_wait(0, &f, &p);  /* the SHARC program the radio started with */
        radio_fpga_ours = 0;
        tx_guard_test_fpga(0);
        if (radio.scope_khz > 1000)     /* stock's scope goes to 1000 kHz */
            radio.scope_khz = 1000;
        e = fpga_test_stock(p);
        say("stock's FPGA, the SHARC%s: %s\n", p ? " (DSPPROG.BIN)" : "", dsp_error(e));
        if (e == DSP_OK && radio.hz)
            radio_restart(radio.hz, radio.mode);
        radio_sub_resend();             /* stock's FPGA too tunes from FP_* */
        radio_hold = 0;
        fpga_trial = 0;
    } else {
        return CMD_USAGE;
    }
    return CMD_OK;
}

/* "tx on [S]|off|drive N|flash|st": transmit by hand (drivers/radio.c,
 * "transmit"), carried out by the task that owns the DSP link. "on"
 * transmits S seconds (default 2, at most 30) on the frequency and in the
 * mode received; "flash" boots stock's SHARC program first, which makes
 * the transmit signal. The safeguards (drivers/tx_guard.h) hold: the band
 * plan, the power ceiling; "drive" and "bias" need "expert on" (USB
 * console only, not saved). */
int cmd_tx(int argc, char **argv)
{
    int ok = 1;

    if (argc >= 1 && !tx_guard_console_ok(argv[0], remote_local())) {
        say("tx %s: refused; the USB console only (not Wi-Fi or Bluetooth)\n", argv[0]);
        return CMD_OK;
    }

    if (argc == 1 && same_text(argv[0], "guard")) {
        guard_state();
        return CMD_OK;
    }
    if (argc == 1 && same_text(argv[0], "clear")) {    /* the latches (high SWR ...) */
        int was = tx_guard_latched();

        if (tx_guard_clear())
            say("tx clear: not now; let go of the PTT and let the transmitter stop\n");
        else if (tx_guard_latched() != TXG_OK)  /* heat, its sensor, the supply: they end by themselves */
            say("tx clear: %s: not a latch, it ends by itself (\"tx guard\")\n", tx_guard_why_text(tx_guard_latched()));
        else if (was != TXG_OK)
            say("tx clear: %s cleared\n", tx_guard_why_text(was));
        else
            say("tx clear: nothing latched\n");
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 2 && same_text(argv[0], "lock")) {     /* PTT Lock */
        if (argc == 2 && same_text(argv[1], "on"))
            tx_guard_set_ptt_lock(1);
        else if (argc == 2 && same_text(argv[1], "off"))
            say("PTT Lock goes off on the screen only: SET > Function > PTT Lock\n");
        else if (argc == 2)
            return CMD_USAGE;
        say("PTT Lock %s\n", tx_guard_ptt_lock() ? "on: the mic and BT PTT key nothing" : "off");
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 2 && same_text(argv[0], "temp")) {     /* the bench check of the PA's heat protection */
        if (argc == 2) {
            int off = same_text(argv[1], "off"), v = -1;

            if (!off)
                v = (int)parse_number(argv[1], 10, &ok);
            if (!off && (!ok || v < 0 || v > 1023))
                return CMD_USAGE;
            if (tx_guard_temp_force(v, remote_local())) {
                say("tx temp: refused; the USB console only\n");
                return CMD_OK;
            }
            LOGW("PA temperature: %s (\"tx temp\", a test; it can only make transmit stricter)",
                 off ? "the sensor's again" : "a made-up reading");
            delay_ms(50);               /* the radio task takes it at its next poll */
        }
        readings_state();
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 2 && same_text(argv[0], "volt")) {     /* the bench check of a supply too high */
        if (argc == 2) {
            int off = same_text(argv[1], "off"), v = -1;

            if (!off)
                v = (int)parse_number(argv[1], 10, &ok);
            if (!off && (!ok || v < 0 || v > 1023))
                return CMD_USAGE;
            if (tx_guard_supply_force(v, remote_local())) {
                say("tx volt: refused; the USB console only\n");
                return CMD_OK;
            }
            LOGW("supply voltage: %s (\"tx volt\", a test; it can only make transmit stricter)",
                 off ? "the reading's again" : "a made-up reading");
            delay_ms(50);               /* the radio task takes it at the next reading */
        }
        readings_state();
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 2 && same_text(argv[0], "tot")) {      /* the time-out timer */
        if (argc == 2) {
            int m = parse_number(argv[1], 10, &ok);

            if (!ok || m < 1 || m > TX_GUARD_TOT_MAX)
                return CMD_USAGE;
            tx_guard_set_tot(m);
            say("(until the next start: SET > Function > Time-Out Timer keeps it)\n");
        }
        say("time-out timer %d min\n", tx_guard_tot_min());
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 2 && same_text(argv[0], "region")) {   /* whose band plan */
        if (argc == 2) {
            int r = tx_guard_region_of_name(argv[1]);
            struct settings s;

            if (r < 0)
                return CMD_USAGE;
            int why = tx_guard_region_why(r, remote_local());

            if (why != TXG_RGN_OK || tx_guard_set_region(r, remote_local())) {
                /* which rule, so the operator knows what to change (#277) */
                say("tx region: refused; %s\n", why == TXG_RGN_JP ? "a J radio keeps Japan's plan"
                    : why == TXG_RGN_LINK ? "a wider plan is set from the USB console only, with Transmit OFF; this console is not the USB cable's"
                    : "Transmit is ON: turn it OFF first (SET > Function > Transmit), then type this again");
                return CMD_OK;
            }
            if (settings_get && settings_set) {     /* kept for the next start */
                settings_get(&s);
                s.tx_region = (uint8_t)tx_guard_region_saved(r);
                settings_set(&s);
            } else {
                say("(until the next start: no settings here)\n");
            }
        }
        say("band plan: %s%s; the radio's own: %s\n", tx_guard_region_name(tx_guard_region()),
            tx_guard_radio_jp() ? " (J radio)" : "", tx_guard_region_name(tx_guard_radio_plan()));
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 2 && same_text(argv[0], "bench4m")) {     /* the 4 m bench check (docs/TX_4M.md) */
        if (argc == 2) {
            int on = same_text(argv[1], "on");

            if (!on && !same_text(argv[1], "off"))
                return CMD_USAGE;
            if (tx_guard_bench4m(on, remote_local())) {
                say("tx bench4m: refused; %s\n", tx_guard_radio_jp() ? "not on a J radio"
                    : "from the USB console only, with Transmit OFF (SET > Function)");
                return CMD_OK;
            }
            if (on)
                LOGW("4 m bench check ON (USB console): 70.000-70.500 MHz into a dummy load only, at most %d %%",
                     TX_GUARD_4M_BENCH_PCT);
            else
                LOGW("4 m bench check OFF");
        }
        say("4 m bench check %s\n", tx_guard_bench4m_on()
            ? "ON: a dummy load only; 1 % on every band; the operator's own keying on 4 m; not saved"
            : "off");
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 3 && same_text(argv[0], "bench60m")) {    /* the 60 m bench check (docs/TX_60M.md) */
        if (argc >= 2) {
            int on = same_text(argv[1], "on");
            int ok = 1;
            uint32_t pct = argc == 3 ? parse_number(argv[2], 10, &ok) : (uint32_t)on;

            if ((!on && (argc == 3 || !same_text(argv[1], "off"))) ||
                (argc == 3 && (!ok || pct < 1 || pct > 100)))
                return CMD_USAGE;
            if (tx_guard_bench60m((int)pct, remote_local())) {
                say("tx bench60m: refused; %s\n", tx_guard_radio_jp() ? "not on a J radio"
                    : "from the USB console only, with Transmit OFF (SET > Function)");
                return CMD_OK;
            }
            if (on)
                LOGW("60 m bench check ON (USB console): Canada's 60 m into a dummy load only, at most %d %%", (int)pct);
            else
                LOGW("60 m bench check OFF");
        }
        bench60m_state();
        return CMD_OK;
    }
    if (argc >= 1 && argc <= 3 && same_text(argv[0], "bench630m")) {    /* the 630 m bench check (docs/TX_630M.md) */
        if (argc >= 2) {
            int on = same_text(argv[1], "on");
            int ok = 1;
            uint32_t pct = argc == 3 ? parse_number(argv[2], 10, &ok) : (uint32_t)on;

            if ((!on && (argc == 3 || !same_text(argv[1], "off"))) ||
                (argc == 3 && (!ok || pct < 1 || pct > 100)))
                return CMD_USAGE;
            if (tx_guard_bench630m((int)pct, remote_local())) {
                say("tx bench630m: refused; %s\n", tx_guard_radio_jp() ? "not on a J radio"
                    : "from the USB console only, with Transmit OFF (SET > Function)");
                return CMD_OK;
            }
            if (on)
                LOGW("630 m bench check ON (USB console): a dummy load only, 630 m goes up to %d %%", (int)pct);
            else
                LOGW("630 m bench check OFF");
        }
        bench630m_state();
        return CMD_OK;
    }
    if (argc == 2 && same_text(argv[0], "expert")) {
        int on = same_text(argv[1], "on");

        if (!on && !same_text(argv[1], "off"))
            return CMD_USAGE;
        if (tx_guard_set_expert(on, remote_local())) {
            say("tx expert: refused; the USB console only\n");
            return CMD_OK;
        }
        if (!on)
            radio_tx_drive = radio_tx_fidv = radio_tx_didv = -1;     /* by hand: gone */
        say("expert %s%s\n", on ? "on" : "off",
            on ? ": raw tx drive / tx bias from USB until off or power-off, under the ceiling" : "");
        return CMD_OK;
    }

    if (argc >= 1 && same_text(argv[0], "on")) {
        int sec = argc > 1 ? parse_number(argv[1], 10, &ok) : 2;

        if (!ok || sec < 1)
            return CMD_USAGE;
        radio_tx_ask(sec, TXG_SRC_ASKED);   /* refused in radio.c while Transmit is OFF */
        for (int i = 0; i < 50 && !radio_tx.on; i++)
            delay_ms(10);
        if (radio_tx.on)                /* radio.c's cap, 30 s: "tx on 31" keys 30 */
            say("transmitting, %d s%s\n", tx_guard_ask_s(TXG_SRC_ASKED, sec),
                tx_guard_ask_s(TXG_SRC_ASKED, sec) < sec ? " (the most)" : "");
        else
            say("did not start (%d s asked)\n", sec);
        if (!radio_tx.on && !tx_guard_enabled())
            say("transmit is off: SET > Function > Transmit on the radio turns it on\n");
        return CMD_OK;
    } else if (argc >= 1 && same_text(argv[0], "off")) {
        radio_want_tx = 0;
    } else if (argc == 2 && same_text(argv[0], "readings")) {
        radio_sub_readings = same_text(argv[1], "on");
    } else if (argc >= 1 && argc <= 2 && same_text(argv[0], "ref")) {
        /* the reference oscillator's trim (radio.c REFV), hex 0..1FF */
        if (argc == 2) {
            int v = parse_number(argv[1], 16, &ok);

            if (!ok || v < 0 || v > 0x1FF)
                return CMD_USAGE;
            radio_ref_trim(v);
        }
        say("reference trim %03x of 1ff\n", radio_ref);
    } else if (argc == 2 && same_text(argv[0], "drive")) {
        int v = parse_number(argv[1], 16, &ok);

        if (!ok || v < 0 || v > 0xFF)
            return CMD_USAGE;
        if (!raw_ok("drive"))
            return CMD_OK;
        radio_tx_drive = v;
    } else if (argc == 2 && same_text(argv[0], "power")) {
        int v = parse_number(argv[1], 10, &ok);

        if (!ok || v < 0 || v > 100)
            return CMD_USAGE;
        if (v > tx_guard_max_power()) {
            say("power %d%% asked: held at the ceiling, %d%% (SET > Function > Max TX Power, build cap %d%%)\n",
                v, tx_guard_max_power(), TX_GUARD_POWER_MAX_PCT);
            v = tx_guard_max_power();
        }
        if (v != tx_guard_power(v))     /* every drive is held to it (tx_guard_drive_target); not kept */
            say("power %d%% set; at most %d%% goes out now: %s\n", v, tx_guard_power(v), tx_guard_ceiling_text());
        radio_tx_power = v;
        radio_tx_drive = -1;            /* the drive from the power table */
    } else if (argc == 2 && same_text(argv[0], "comp")) {
        /* COMP by hand (not saved): off, or on at level 0..10 */
        if (same_text(argv[1], "off")) {
            radio_comp_on = 0;
        } else {
            int v = parse_number(argv[1], 10, &ok);

            if (!ok || v < 0 || v > 10)
                return CMD_USAGE;
            radio_comp_level = v;
            radio_comp_on = 1;
        }
    } else if (argc == 2 && same_text(argv[0], "level")) {
        int v = parse_number(argv[1], 16, &ok);

        if (!ok || v < 0 || v > 0xFF)
            return CMD_USAGE;
        radio_tx_level = v;
    } else if (argc == 2 && same_text(argv[0], "bias") && same_text(argv[1], "cal")) {
        radio_tx_fidv = radio_tx_didv = -1;     /* the radio's calibration */
    } else if (argc == 3 && same_text(argv[0], "bias")) {
        int f = parse_number(argv[1], 16, &ok), d;

        if (!ok || f < 0 || f > 0xFF)
            return CMD_USAGE;
        d = parse_number(argv[2], 16, &ok);
        if (!ok || d < 0 || d > 0xFF)
            return CMD_USAGE;
        if (!raw_ok("bias"))
            return CMD_OK;
        radio_tx_fidv = f;              /* used from the next "tx on" */
        radio_tx_didv = d;
    } else if (argc == 2 && same_text(argv[0], "subcmd")) {
        int v = parse_number(argv[1], 16, &ok);

        if (!ok || v < 0 || v > 0xFF)
            return CMD_USAGE;
        if (!raw_hw_ok("tx subcmd"))
            return CMD_OK;
        radio_sub_cmd = v;
        for (int i = 0; i < 100 && radio_sub_cmd >= 0; i++)
            delay_ms(10);
    } else if (argc == 3 && same_text(argv[0], "sub")) {
        int r = parse_number(argv[1], 10, &ok), v;

        if (!ok || r < 0 || r > 21)
            return CMD_USAGE;
        v = parse_number(argv[2], 16, &ok);
        if (!ok || v < 0 || v > 0xFF)
            return CMD_USAGE;
        if (r >= SUB_FREQ_REG_FIRST && r <= SUB_FREQ_REG_LAST) {
            /* the sub-CPU's frequency registers: only radio_set() writes
             * them, after radio_can_tune (cellular never, 47 CFR 15.121) */
            say("tx sub %d: refused; registers %d..%d are the frequency: tune it instead\n",
                r, SUB_FREQ_REG_FIRST, SUB_FREQ_REG_LAST);
            return CMD_OK;
        }
        if (!raw_hw_ok("tx sub"))
            return CMD_OK;
        radio_sub_val = v;
        radio_sub_reg = r;
        for (int i = 0; i < 100 && radio_sub_reg >= 0; i++)
            delay_ms(10);
    } else if (argc >= 1 && same_text(argv[0], "flash")) {
        radio_want_dsp_flash = 1;
        for (int i = 0; i < 300 && radio_want_dsp_flash; i++)
            delay_ms(10);
    } else if (argc > 0 && !same_text(argv[0], "st")) {
        return CMD_USAGE;
    }
    say("%s, power %d%% drive %02x%s level %02x bias %02x %02x; FORL %d max %d, REFL %d max %d, IDL %d max %d; idle %d %d %d; last %lu ms\n",
        radio_tx.on ? "transmitting" : "receiving", radio_tx_power, radio_tx.drive,
        radio_tx_drive >= 0 ? " (by hand)" : "", radio_tx_level,
        radio_tx.fidv, radio_tx.didv,
        radio_tx.now[0], radio_tx.max[0], radio_tx.now[1], radio_tx.max[1],
        radio_tx.now[2], radio_tx.max[2], radio_tx.idle[0], radio_tx.idle[1], radio_tx.idle[2],
        (unsigned long)radio_tx.ms);
    {
        int po = radio_tx_po_mw(radio.band, radio_tx.max[0]);
        int id = radio_tx_id_ma(radio_tx.max[2]);

        if (po < 0)
            say("highest: Po -- (no calibration on this band), ");
        else
            say("highest: Po %d.%02d W, ", po / 1000, po % 1000 / 10);
        say("ID %d.%02d A\n", id / 1000, id % 1000 / 10);
    }
    {   /* SWR from the last pair of readings (FORL and REFL together) */
        int g = radio_tx_gamma(radio.band, radio_tx.now[0], radio_tx.now[1]);
        int swr = radio_tx_swr_x10(g);

        if (g < 0)
            say("SWR -- (no calibration on this band)\n");
        else
            say("SWR %d.%d (|G| %d/1023, from FORL %d REFL %d)\n", swr / 10, swr % 10, g,
                radio_tx.now[0], radio_tx.now[1]);
    }
    say("ALCL (sub-CPU): last %d, %d..%d; ALC %d%% of the scale\n", radio_tx.alcl, radio_tx.alcl_min,
        radio_tx.alcl_max, radio_tx_alc_pct(radio.band, radio_tx.alcl));
    say("COMP %s level %d; its meter %d.%d dB\n", radio_comp_on ? "on" : "off", radio_comp_level,
        radio_tx.comp_db10 / 10, radio_tx.comp_db10 < 0 ? 0 : radio_tx.comp_db10 % 10);
    say("AN0..7 before:");
    for (int i = 0; i < 8; i++)
        say(" %d", radio_tx.an_rx[i]);
    say("\n        last:");
    for (int i = 0; i < 8; i++)
        say(" %d", radio_tx.an_tx[i]);
    say("\n");
    say("sub readings before:");
    for (int i = 0; i < 24; i++)
        say(" %02x", radio_tx.sub_rx[i]);
    say("\n              end:");
    for (int i = 0; i < 24; i++)
        say(" %02x", radio_tx.sub_tx[i]);
    say("\n              now:");
    for (int i = 0; i < 24; i++)
        say(" %02x", sublink_regs()[0x20 + i]);
    say("\n");
    readings_state();
    return CMD_OK;
}

static const char *const mode_names[RADIO_MODES] = {
    "lsb", "usb", "cw", "cw-r", "rtty", "am", "fm", "wfm",
    "dv", "dmr", "ysf", "p25", "m17", "nxdn48", "nxdn96", "rtty-r", "fdv",
};

/* "fm [MHZ] [VOL|MODE]": what to receive, as a request; the task that owns
 * the DSP link (radio_poll) carries it out. MHZ may have decimals ("7.074"). */
int cmd_fm(int argc, char **argv)
{
    int mode = -1;

    if (argc == 2 && same_text(argv[0], "status")) {     /* fm status on|off */
        radio_status_on = same_text(argv[1], "on");
        if (!radio_status_on)
            radio.smeter = -1;          /* the meter shows no reading */
        argc = 0;
    } else if (argc == 2 && same_text(argv[0], "sql")) {  /* fm sql 0-255 */
        int ok;
        int v = parse_number(argv[1], 10, &ok);

        if (!ok)
            return CMD_USAGE;
        radio_sql(v);
        argc = 0;
    }
    if (argc > 0) {
        const char *s = argv[0];
        uint32_t hz = 0, unit = 1000000;
        int digits = 0;

        while (*s >= '0' && *s <= '9')
            hz = hz * 10 + (uint32_t)(*s++ - '0'), digits++;
        hz *= 1000000;
        if (*s == '.')
            for (s++; *s >= '0' && *s <= '9' && unit > 1; s++)
                unit /= 10, hz += (uint32_t)(*s - '0') * unit;
        if (*s || !digits)
            return CMD_USAGE;
        if (argc > 1)
            for (int m = 0; m < RADIO_MODES; m++)
                if (same_text(argv[1], mode_names[m]))
                    mode = m;
        radio_request(hz, mode);
    }
    if (argc > 1 && mode < 0) {
        int ok;
        int v = parse_number(argv[1], 10, &ok);

        if (!ok)
            return CMD_USAGE;
        radio_want_volume = v;
    }
    for (int i = 0; i < 20 && ((radio_want_hz && radio_want_hz != radio.hz) ||
                               (radio_want_volume >= 0 && radio_want_volume != radio.volume)); i++)
        delay_ms(10);
    say("%s %lu.%06lu MHz (band record %d), AF %d%s\n",
        radio.mode >= 0 && radio.mode < RADIO_MODES ? mode_names[radio.mode] : "?",
        (unsigned long)(radio.hz / 1000000), (unsigned long)(radio.hz % 1000000), radio.band,
        radio.volume, radio.rx ? "" : " (not set up)");
    if (radio.rx)
        say("S-meter %03x%s, SQL %d, squelch %s\n", radio.smeter < 0 ? 0 : radio.smeter,
            radio.ovf ? " OVF" : "",
            radio.sql, radio.squelch_open ? "open" : "closed");
    if (radio.rx) {
        unsigned n = radio_words_n;

        say("status words (%u so far), the last:", n);
        for (unsigned i = n > RADIO_WORDS ? n - RADIO_WORDS : 0; i < n; i++)
            say(" %08lx", (unsigned long)radio_words[i % RADIO_WORDS]);
        say("\npolls %u, unanswered %u, P7_6 high after a frame %u, commands that waited %u\n",
            radio_link.polls, radio_link.silent, dsp_stale, radio_link.waited);
    }
    return CMD_OK;
}

/* "scope": is the band scope's stream coming (drivers/scope_rx.c)? Without an
 * argument the word rate and the status registers; "raw N" the last N words
 * as they came, both slots. */
int cmd_scope(int argc, char **argv)
{
    if (!scope_stats.on) {
        say("scope not started (the DSP did not start)\n");
        return CMD_OK;
    }
    if (argc >= 2 && same_text(argv[0], "ssif")) {
        int ok = 1, n = parse_number(argv[1], 10, &ok);

        if (!ok || scope_use_ssif(n) < 0)
            return CMD_USAGE;
        say("the DMA now from SSIF%d\n", n);
        return CMD_OK;
    }
    if (argc >= 2 && same_text(argv[0], "play")) {
        /* experiment: the test pattern to the SHARC on DCR_PLAY (play_tx.c) */
        if (same_text(argv[1], "lag")) {
            /* the round trip, 20 times 50 ms apart: words (two a 48 kHz
             * frame) and microseconds */
            for (int i = 0; i < 20; i++) {
                int l = play_lag();

                say("%d words, %d us%s", l, l < 0 ? -1 : l * 125 / 12, i % 5 == 4 ? "\n" : "; ");
                delay_ms(50);
            }
            return CMD_OK;
        }
        if (same_text(argv[1], "on"))
            play_start();
        else if (same_text(argv[1], "off"))
            play_stop();
        say("play %s: %lu halves, %lu restarts; SSISR %08lx, DMA CHSTAT %08lx, at %08lx\n",
            play_stats.on ? "on" : "off", (unsigned long)play_stats.halves,
            (unsigned long)play_stats.restarts, (unsigned long)play_stats.ssisr,
            (unsigned long)play_stats.chstat, (unsigned long)play_stats.crsa);
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "raw")) {
        /* the words in "dv"'s buffer, idle between the console's commands:
         * not 16 KB of .bss of their own */
        uint32_t *w = scope_dv;
        int ok = 1, n = argc >= 2 ? parse_number(argv[1], 10, &ok) : 64;

        if (!ok || n < 1)
            return CMD_USAGE;
        if (scope_dv_n >= 0) {
            say("scope dv is capturing: try again after it\n");
            return CMD_OK;
        }
        n = scope_newest(w, n > SCOPE_DV ? SCOPE_DV : n);
        for (int i = 0; i < n; i++)
            say("%08lx%s", (unsigned long)w[i], i % 8 == 7 || i == n - 1 ? "\n" : " ");
        return CMD_OK;
    }
    if (argc >= 2 && same_text(argv[0], "dv")) {
        /* dv N: N words of the DSP's probe (its 7C word, src/dsp/main.c
         * probe_word(), sent in SSIF3's slot 0 with the top bits 11), 16
         * a line: 2 hex digits the word's count (the sample's index, low 6
         * bits), 4 the sample. */
        int ok = 1, n = parse_number(argv[1], 10, &ok);

        if (!ok || n < 1)
            return CMD_USAGE;
        if (n > SCOPE_DV)
            n = SCOPE_DV;
        scope_dv_n = 0;
        /* up to 7 s, longer than the watchdog's 5 (watchdog.h): this is
         * the remote task, which feeds it, so it does here too */
        for (int t = 0; t < 700 && scope_dv_n < n; t++) {
            delay_ms(10);
            if (watchdog_feed)
                watchdog_feed();
        }
        n = scope_dv_n < n ? scope_dv_n : n;
        scope_dv_n = -1;
        say("dv %d\n", n);
        for (int i = 0; i < n; i++)
            say("%02lx%04lx%s", (unsigned long)(scope_dv[i] >> 24 & 0x3F),
                (unsigned long)(scope_dv[i] >> 8 & 0xFFFF), i % 16 == 15 || i == n - 1 ? "\n" : " ");
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "cap")) {
        int n;

        if (scope_dv_n >= 0) {          /* its buffer is "dv"'s, as raw's */
            say("scope dv is capturing: try again after it\n");
            return CMD_OK;
        }
        scope_cap_n = 0;                /* armed: scope_poll() fills it */
        for (int t = 0; t < 200 && scope_cap_n < SCOPE_CAP; t++)
            delay_ms(10);
        n = scope_cap_n;
        scope_cap_n = -1;
        if (n == 0)
            say("no word with bits 31..30 = 01 in 2 s\n");
        for (int i = 0; i < n; i++)
            say("%08lx%s", (unsigned long)scope_dv[i], i % 8 == 7 || i == n - 1 ? "\n" : " ");
        return CMD_OK;
    }
    {
        uint32_t a = scope_stats.words, m1 = scope_stats.marked01, m2 = scope_stats.marked10;
        uint32_t s0 = scope_sweeps;

        delay_ms(1000);
        say("%lu words a second (01: %lu, 10: %lu), %lu so far, %lu restarts; SSISR %08lx, DMA CHSTAT %08lx\n",
            (unsigned long)(scope_stats.words - a), (unsigned long)(scope_stats.marked01 - m1),
            (unsigned long)(scope_stats.marked10 - m2), (unsigned long)scope_stats.words,
            (unsigned long)scope_stats.restarts,
            (unsigned long)scope_stats.ssisr, (unsigned long)scope_stats.chstat);
        say("%lu lines a second to the screen; sweeps dropped: %lu old tag, %lu cut short\n",
            (unsigned long)(scope_sweeps - s0), (unsigned long)scope_stats.stale,
            (unsigned long)scope_stats.broken);
        say("span %d kHz across: first sweep %lu ms after it was sent; a sweep every %lu ms\n",
            radio.scope_khz, (unsigned long)scope_stats.settle_ms, (unsigned long)scope_stats.sweep_ms);
        say("read late (over 85 ms): %lu times, %lu ms at most\n", (unsigned long)scope_stats.late,
            (unsigned long)scope_stats.pause_ms);
    }
    return CMD_OK;
}

/* "bt on|off|st|send HEX..": the Bluetooth module (drivers/bt.c). "on"
 * powers it (off first if on), and it reconnects what is paired with it;
 * "scan", "found", "pair", "accept", "reject" in APP.BIN (app/bt_cmd.c);
 * "send 07 01 ..." or "send 0701..." sends the frame FE F1 07 01 .. FD.
 * What the module answers goes to the log. */
int cmd_bt(int argc, char **argv)
{
    if (same_text(argv[0], "on")) {
        bt_start();
    } else if (same_text(argv[0], "off")) {
        bt_stop();
    } else if (same_text(argv[0], "st")) {
        say("on %d, connected %d, audio %d, started %d, paired %d, links %d, other %d, stray %d, overruns %d, restarts %d, PTT %d, rx irqs %u bytes %u\n",
            bt.on, bt.connected, bt.audio, bt.booted, bt.paired, bt.link_events, bt.other, bt.stray, bt.overruns, bt.restarts, bt_ptt(),
            bt.rx_irqs, bt.rx_bytes);
        say("AF %d, headset AF %d (the AF knob turns the %s), MIC GAIN %d%%\n", radio.volume,
            radio.bt_volume, radio_af_is_bt() ? "headset's" : "speaker's", radio_mic_gain);
        {
            /* SET > Bluetooth Set's choices: its AF Output key, the headset picked
             * (no settings here: BOOT.BIN links this file too) */
            static const char *const outs[4] = { "AUTO", "SPK", "HEADSET", "BOTH" };
            int k;

            for (k = 0; k < 6 && !bt_prefer[k]; k++)
                ;
            say("AF output %s, headset picked %s\n", outs[radio_audio_out & 3], k < 6 ? "yes" : "none (the first)");
        }
        if (bt.link_n) {                   /* its address masked (bt_frames.h) */
            char hex[3 * sizeof bt.link + 1];

            bt_frame_text(hex, sizeof hex, 1, 0x16, bt.link, bt.link_n, 0, 0);
            say("last link:%s\n", hex);
        }
    } else if (same_text(argv[0], "log") && argc == 2) {
        bt.log_frames = same_text(argv[1], "on");   /* every frame in and out */
    } else if (same_text(argv[0], "link") && argc == 2) {
        bt.link_auto = same_text(argv[1], "on");
        if (!bt.link_auto && bt.audio)
            bt_request((const uint8_t[]){ 0x1B, bt.addr[0], bt.addr[1], bt.addr[2], bt.addr[3], bt.addr[4], bt.addr[5] }, 7);
    } else if (same_text(argv[0], "out") && argc == 2) {
        static const char *const names[4] = { "auto", "spk", "bt", "both" };
        int i;

        for (i = 0; i < 4 && !same_text(argv[1], names[i]); i++)
            ;
        if (i == 4)
            return CMD_USAGE;
        radio_audio_out = i;
    } else if (same_text(argv[0], "send") && argc >= 2) {
        uint8_t b[40];
        int n = 0;

        for (int a = 1; a < argc; a++)
            for (const char *p = argv[a]; p[0] && p[1]; p += 2) {
                char two[3] = { p[0], p[1], 0 };
                int ok = 1, v = parse_number(two, 16, &ok);

                if (!ok || n >= (int)sizeof b)
                    return CMD_USAGE;
                b[n++] = (uint8_t)v;
            }
        if (bt_request(b, n) < 0)
            say("busy\n");
    } else {
        return bt_cmd_more ? bt_cmd_more(argc, argv) : CMD_USAGE;
    }
    return CMD_OK;
}

/* "gps [on|off|raw on|off|send CMD..|cold]": the GNSS receiver (drivers/gps.c).
 * Bare: what it last told; "raw on" logs every line it sends; "send GSOP
 * 1 1000 0" sends "@GSOP 1 1000 0" (its answer goes to the log); "cold"
 * a cold start (@GCD), forgetting what it saved. */
int cmd_gps(int argc, char **argv)
{
    if (argc == 0) {
        say("%s, %s; version %s\n", gps.on ? "on" : "off", gps.answering ? "answering" : "not answering",
            gps.version[0] ? gps.version : "?");
        say("in view (heard): GPS %d (%d), GLONASS %d (%d), Galileo %d (%d), BeiDou %d (%d), QZSS %d (%d); best SNR %d\n",
            gps.in_view[0], gps.heard[0], gps.in_view[1], gps.heard[1], gps.in_view[2], gps.heard[2],
            gps.in_view[3], gps.heard[3], gps.in_view[4], gps.heard[4], gps.best_snr);
        say("fix %d, quality %d, %d satellites", gps.fix, gps.quality, gps.sats);
        if (gps.fix)
            say(", %s%ld.%06ld %s%ld.%06ld, %ld.%ld m", gps.lat_e6 < 0 ? "-" : "",
                (long)(gps.lat_e6 < 0 ? -gps.lat_e6 : gps.lat_e6) / 1000000,
                (long)(gps.lat_e6 < 0 ? -gps.lat_e6 : gps.lat_e6) % 1000000, gps.lon_e6 < 0 ? "-" : "",
                (long)(gps.lon_e6 < 0 ? -gps.lon_e6 : gps.lon_e6) / 1000000,
                (long)(gps.lon_e6 < 0 ? -gps.lon_e6 : gps.lon_e6) % 1000000,
                (long)gps.alt_dm / 10, (long)(gps.alt_dm < 0 ? -gps.alt_dm : gps.alt_dm) % 10);
        say("\n");
        if (gps.time_ok)
            say("UTC %04d-%02d-%02d %02d:%02d:%02d\n", gps.year, gps.month, gps.day, gps.hh, gps.mm, gps.ss);
        say("lines %u, bad checksums %u, overruns %u, bytes %u\n", gps.lines, gps.bad_sums, gps.overruns,
            gps.rx_bytes);
        if (gps_cmd_clock)
            gps_cmd_clock();
    } else if ((same_text(argv[0], "on") || same_text(argv[0], "off")) && argc == 1) {
        gps_set_on(same_text(argv[0], "on"));   /* not kept: the GPS page's key is */
    } else if (same_text(argv[0], "raw") && argc == 2) {
        gps.raw = same_text(argv[1], "on");
    } else if (same_text(argv[0], "cold") && argc == 1) {
        if (gps_request("GCD") < 0)
            say("busy\n");
    } else if (same_text(argv[0], "send") && argc >= 2) {
        char cmd[48];
        int n = 0;

        for (int a = 1; a < argc; a++) {    /* the words again, one space apart */
            if (a > 1 && n < (int)sizeof cmd - 1)
                cmd[n++] = ' ';
            for (const char *p = argv[a]; *p && n < (int)sizeof cmd - 1; p++)
                cmd[n++] = *p;
        }
        cmd[n] = 0;
        if (gps_request(cmd) < 0)
            say("busy\n");
    } else {
        return CMD_USAGE;
    }
    return CMD_OK;
}
