/* The SDK's simulator (tools/make_sdk.py, docs/SDK_PLAN.md): one card app
 * and the kit's page on a PC, with a small made-up receiver. Built into one
 * object file for the SDK, so that nobody needs our source tree to see a
 * page. Nothing here is a radio: no reception, no transmitter.
 *
 *   NAME [-o DIR] [-c CARD.IMG] [-f HZ MODE] SCRIPT
 *
 * It is the app kit's main program (apps/kit/app_kit.c) on one thread, as
 * sim_app.c is for our own apps with all of ShackBox behind them. The card
 * is a FAT image read at the start and written back at the end if the app
 * wrote on it (sdk.py makes it). Its script (docs/MAKE_AN_APP.md):
 *
 *   wait MS | shot FILE.png | fit | audio FILE | disc FILE | echo WORDS
 *   ui touch X Y MS | ui key NAME | ui dial NAME STEPS | card out|in
 *   and the app's own console commands
 *
 * No sscanf, strtol or the like: a C library of 2023 and later gives those
 * new names, and the SDK's object would not link on an older Linux. */
#define _GNU_SOURCE
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include "FreeRTOS.h"
#include "task.h"
#include "adc.h"
#include "app_kit.h"
#include "board.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "handover.h"
#include "host.h"
#include "input.h"
#include "kit_keys.h"
#include "kit_launch.h"
#include "kit_page.h"
#include "kit_radio.h"
#include "kit_ui.h"
#include "launch.h"
#include "lib.h"
#include "log.h"
#include "lv_port.h"
#include "lvgl.h"
#include "radio.h"
#include "remote.h"
#include "sd.h"
#include "scope_rx.h"
#include "sd_paths.h"
#include "settings.h"
#include "sim.h"
#include "status_bar.h"
#include "sublink.h"
#include "tx_guard.h"
#include "ui_inject.h"

static int exiting, gone, stopped;

/* ---------------------------------------------------- the app kit's, here */

void app_kit_exit(void) { exiting = 1; }
int app_kit_exiting(void) { return exiting; }
int app_kit_radio_up(void) { return radio.hz != 0; }

struct handover sim_handover;
uint8_t sim_launch[LAUNCH_SIZE] __attribute__((aligned(4)));

/* ------------------------------------------------------ the console's words */

int sim_verbose;

void say(const char *fmt, ...)
{
    char t[1024];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    fputs(t, stdout);
}

/* as remote/console.c's */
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
        v = v * (uint32_t)base + (uint32_t)d;
    }
    *ok = n > 0;
    return v;
}

int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

/* ------------------------------------------------------ a small receiver */

struct radio_state radio;
struct radio_tx_state radio_tx;
struct radio_keyer radio_key;
int radio_fpga_ours;
volatile uint32_t radio_want_hz;
volatile int radio_want_mode = -1, radio_want_volume = -1, radio_want_rf_gain = -1, radio_want_preamp = -1;
static int audio_on;

void radio_request(uint32_t hz, int mode)
{
    radio_want_hz = hz;
    radio_want_mode = mode;
}

int radio_mode_ok(int mode, uint32_t hz)
{
    return ((mode >= 0 && mode <= RADIO_WFM && mode != RADIO_CWR) || mode == KIT_DISC_12K5 || mode == KIT_DISC_6K25) &&
           radio_can_tune(hz);
}

int radio_func_ok(int func, int mode)
{
    (void)mode;
    return func == RADIO_FUNC_PREAMP && radio.hz && radio.hz < 74800000;    /* HF and 6 m, as radio.c */
}

void radio_sql(int v) { radio.sql = v; }
int radio_smeter_db(int m) { return m * 114 / 0x3FF - 54; }
void radio_audio_use(int who, int on) { audio_on = on ? audio_on | who : audio_on & ~who; }
int radio_phones(void) { return 0; }
int radio_ptt_held(void) { return 0; }
int radio_tx_possible(void) { return 0; }
int tx_guard_test_fpga_state(void) { return TXG_FPGA_RELEASE; }

static uint32_t random16(void)
{
    static uint32_t seed = 12345;

    seed = seed * 1103515245u + 12345u;
    return seed >> 16;
}

static void radio_turn(void)
{
    if (radio_want_hz) {
        radio.hz = radio_want_hz;
        if (radio_want_mode >= 0)
            radio.mode = radio_want_mode;
        radio.band = 0;
        radio_want_hz = 0;
    }
    radio_want_mode = -1;
    if (radio_want_volume >= 0)
        radio.volume = radio_want_volume;
    if (radio_want_rf_gain >= 0)
        radio.rf_gain = radio_want_rf_gain;
    if (radio_want_preamp >= 0)
        radio.preamp = radio_want_preamp;
    radio_want_volume = radio_want_rf_gain = radio_want_preamp = -1;
    /* a signal that comes and goes, S3 to S9 */
    radio.smeter = 0x90 + (int)(0x60 * sin(sim_ms / 700.0)) + (int)(random16() % 16);
    radio.squelch_open = 1;
}

/* ---------------------------------------------------- the rest of a radio */

struct gps_state gps;

void gps_init(void) { gps.on = gps.answering = gps.fix = gps.time_ok = 1; }
void gps_set_on(int on) { gps.on = on; }

/* a made-up day, 2026-01-01 12:00:00 UTC at the start: every run is the same */
static void gps_turn(void)
{
    uint32_t s = sim_ms / 1000;

    gps.year = 2026, gps.month = 1, gps.day = 1;
    gps.hh = 12 + (int)(s / 3600 % 12), gps.mm = (int)(s / 60 % 60), gps.ss = (int)(s % 60);
    gps.rmc_ms = sim_ms;
}

void kit_status_battery(struct ui_status *s) { s->batt_pct = 80; s->power = UI_PWR_BATTERY; }
void kit_status_net(struct ui_status *s) { s->wifi = UI_WIFI_OFF; }
int tz_clock_offset_q(void) { return 0; }
int lang_card_chosen(int saved) { (void)saved; return 0; }
int lang_card_load_if(int use) { (void)use; return 0; }
int theme_card_start(const struct settings *s) { (void)s; return 0; }
int theme_card_take(void) { return 0; }
void theme_card_poll(void) { }

static struct settings settings;

void settings_get(struct settings *s) { *s = settings; }
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg) { fn(&settings, arg); }
int remote_busy(void) { return 0; }

/* the keys and dials come from the script, not from the board */
unsigned adc_read(int ch) { (void)ch; return 0xFFF; }
const uint8_t *sublink_regs(void) { static const uint8_t none[256]; return none; }
const struct sublink_stats *sublink_stats(void) { static const struct sublink_stats none; return &none; }
const char *check_head(const uint8_t *file, uint32_t size, uint32_t limit) { return "not here"; }

void rtos_recover(const char *why)      /* LVGL's assert (gui/lv_conf.h): the end, as on the radio */
{
    fprintf(stderr, "sim: the app stopped: %s\n", why);
    exit(3);
}

/* ------------------------------------------------------------- the card */

static uint8_t *image;
static size_t image_size;
static int card_in;

uint32_t ic705_dir;
int card_result = E_NOCARD;

int sd_card_present(void) { return card_in; }

int card_open(void)
{
    uint32_t size;
    int r = card_in ? fat_mount() : E_NOCARD;

    if (!r)
        r = fat_find_in(0, SDP_OLD_HOME, 1, &ic705_dir, &size);
    if (r)
        ic705_dir = 0;
    return card_result = r;
}

static int card_read(const char *file)
{
    FILE *f = fopen(file, "rb");
    long n;

    if (!f || fseek(f, 0, SEEK_END) || (n = ftell(f)) <= 0 || n % 512 || fseek(f, 0, SEEK_SET) ||
        !(image = malloc((size_t)n)) || fread(image, 1, (size_t)n, f) != (size_t)n) {
        fprintf(stderr, "sim: %s: not a card image\n", file);
        return -1;
    }
    fclose(f);
    image_size = (size_t)n;
    host_card(image, (uint32_t)n);
    card_in = 1;
    return 0;
}

static int card_write(const char *file)
{
    FILE *f;

    if (!image || !host_card_writes())
        return 0;
    if (!(f = fopen(file, "wb")) || fwrite(image, 1, image_size, f) != image_size || fclose(f)) {
        fprintf(stderr, "sim: %s: not written: %s\n", file, strerror(errno));
        return -1;
    }
    return 0;
}

/* ------------------------------------------------------- the main loop */

uint16_t *sim_fb;
char sim_out[512] = ".";
static FILE *audio_file;                /* 16-bit little-endian mono, 16 kHz */
static FILE *disc_file;                 /* the same, 24 kHz: the FM discriminator */

void (*scope_rx_sample)(int tag, int16_t s);
volatile int radio_link_wide;
static int keying_refused;
void tx_guard_set_rx_page(int on) { keying_refused = on; }

static int16_t next_sample(FILE **f, const char *name)
{
    uint8_t b[2];

    if (*f) {
        if (fread(b, 1, 2, *f) == 2)
            return (int16_t)(b[0] | b[1] << 8);
        fclose(*f);
        *f = 0;
        printf("%s ended\n", name);
    }
    return (int16_t)((int)(random16() % 400) - 200);    /* an empty band's hiss */
}

static void leave(void)
{
    struct launch_out o;

    gone = 1;
    if (app_def.leaving)
        app_def.leaving();
    launch_out_get(LAUNCH_OUT(LAUNCH_BLOCK), handover_seq(HANDOVER), &o);
    printf("app EXIT%s%s\n", o.msg[0] ? ": " : "", o.msg);
}

void sim_step(void)
{
    struct input_event e;

    while (ui_inject_get(&e)) {
        if (app_def.shell)
            app_def.shell->input(&e);
        else if (kit_key_leaves(&e, app_def.input ? app_def.input(&e) : 0))
            app_kit_exit();
        if (e.type == INPUT_TOUCH)
            lv_port_touch(e.id != TOUCH_UP, e.x, e.y);
    }
    if (app_def.shell)
        app_def.shell->pass();
    lv_timer_handler();
    if (app_def.radio_tick)
        app_def.radio_tick();
    if (sim_ms % 10 == 0) {
        radio_turn();
        if (app_def.radio_poll)
            app_def.radio_poll();
    }
    if (sim_ms % 20 == 0 && !gone) {
        if (app_def.shell)
            app_def.shell->card_turn();
        if (app_def.card_poll)
            app_def.card_poll();
        if (exiting && !(app_def.card_busy && app_def.card_busy()))
            leave();
    }
    if (sim_ms % 100 == 0) {
        gps_turn();
        if (app_def.gui_tick)
            app_def.gui_tick();
    }
    if (audio_on)                       /* 16 kHz: 80 samples in 5 ms */
        for (int i = 0; i < 80; i++) {
            int16_t s = next_sample(&audio_file, "audio");

            kit_rx_sample(KIT_RX_MAIN, s);
            if (app_def.audio_sample)
                app_def.audio_sample(s);
        }
    if (scope_rx_sample && keying_refused && (radio.mode == KIT_DISC_12K5 || radio.mode == KIT_DISC_6K25))
        for (int i = 0; i < 120; i++)   /* 24 kHz: 120 samples in 5 ms */
            scope_rx_sample(SCOPE_TAG_RX, next_sample(&disc_file, "disc"));
    sim_tasks_run();
    sim_ms += 5;
}

void sim_run(uint32_t ms)
{
    for (uint32_t until = sim_ms + ms; (int32_t)(sim_ms - until) < 0; )
        sim_step();
}

static int shot(const char *name)
{
    char path[1024];

    lv_refr_now(0);
    snprintf(path, sizeof path, name[0] == '/' ? "%.0s%s" : "%s/%s", sim_out, name);
    if (sim_png_write(path, sim_fb, LCD_W, LCD_H)) {
        fprintf(stderr, "sim: %s: %s\n", path, strerror(errno));
        return -1;
    }
    printf("shot %s\n", name);
    return 0;
}

/* a finger held for some time of the radio's */
static int touch(char **argv)
{
    char t[48];
    int ok;
    uint32_t ms = parse_number(argv[2], 10, &ok);

    snprintf(t, sizeof t, "touch down %.8s %.8s", argv[0], argv[1]);
    if (!ok || !ui_remote_input(t)) {
        fprintf(stderr, "sim: ui touch X Y MS: X 0 to %d, Y 0 to %d\n", LCD_W - 1, LCD_H - 1);
        return -1;
    }
    sim_run(ms);
    snprintf(t, sizeof t, "touch up %.8s %.8s", argv[0], argv[1]);
    ui_remote_input(t);
    sim_run(50);
    return 0;
}

int sim_command(char *line)
{
    char *argv[12], *p;
    int argc = 0, ok;

    for (p = line; *p && *p != '\r' && *p != '\n' && *p != '#'; p++)
        ;
    *p = 0;
    for (p = line; *p && argc < 12; ) {
        while (*p == ' ' || *p == '\t')
            *p++ = 0;
        if (*p)
            argv[argc++] = p;
        while (*p && *p != ' ' && *p != '\t')
            p++;
    }
    if (!argc)
        return 0;
    if (same_text(argv[0], "wait") && argc == 2) {
        uint32_t ms = parse_number(argv[1], 10, &ok);

        if (ok)
            sim_run(ms);
        return ok ? 0 : -1;
    }
    if (same_text(argv[0], "shot") && argc == 2)
        return shot(argv[1]);
    if (same_text(argv[0], "fit") && argc == 1)
        return sim_fit() + sim_fit_text() ? -1 : 0;
    if (same_text(argv[0], "echo")) {
        for (int i = 1; i < argc; i++)
            printf("%s%c", argv[i], i + 1 < argc ? ' ' : '\n');
        return 0;
    }
    if ((same_text(argv[0], "audio") || same_text(argv[0], "disc")) && argc == 2) {
        FILE **f = same_text(argv[0], "disc") ? &disc_file : &audio_file;

        if (*f)
            fclose(*f);
        if (!(*f = fopen(argv[1], "rb"))) {
            fprintf(stderr, "sim: %s: %s: %s\n", argv[0], argv[1], strerror(errno));
            return -1;
        }
        return 0;
    }
    if (same_text(argv[0], "card") && argc == 2 && image) {
        card_in = same_text(argv[1], "in");
        ic705_dir = 0;
        card_open();
        return 0;
    }
    if (same_text(argv[0], "ui") && argc == 5 && same_text(argv[1], "touch"))
        return touch(argv + 2);
    if (same_text(argv[0], "ui") && argc >= 2 && kit_ui_cmd(argc - 1, argv + 1) == CMD_OK) {
        sim_run(50);
        return 0;
    }
    for (int i = 0; i < app_def.n_commands; i++)
        if (same_text(argv[0], app_def.commands[i].name) && argc - 1 >= app_def.commands[i].min_args &&
            app_def.commands[i].run(argc - 1, argv + 1) != CMD_USAGE) {
            sim_run(50);
            return 0;
        }
    fprintf(stderr, "sim: not understood: %s\n", argv[0]);
    return -1;
}

static int script(const char *file)
{
    char line[512], was[512];
    FILE *f = fopen(file, "r");
    int n = 0, r = 0;

    if (!f) {
        fprintf(stderr, "sim: %s: %s\n", file, strerror(errno));
        return -1;
    }
    while (!r && fgets(line, sizeof line, f)) {
        n++;
        snprintf(was, sizeof was, "%s", line);
        if ((r = sim_command(line)))
            fprintf(stderr, "sim: %s:%d: stopped at: %s", file, n, was);
    }
    fclose(f);
    return r;
}

int main(int argc, char **argv)
{
    static const char *const modes[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM" };
    const char *card = 0, *file = 0;
    uint32_t hz = 14074000;
    int mode = RADIO_USB, ok = 1, bad = 0;
    struct launch_in in;

    for (int i = 1; i < argc; i++) {
        if (same_text(argv[i], "-o") && i + 1 < argc)
            snprintf(sim_out, sizeof sim_out, "%s", argv[++i]);
        else if (same_text(argv[i], "-c") && i + 1 < argc)
            card = argv[++i];
        else if (same_text(argv[i], "-f") && i + 2 < argc) {
            hz = parse_number(argv[++i], 10, &ok);
            for (mode = 7, i++; mode >= 0 && !same_text(argv[i], modes[mode]); mode--)
                ;
            bad |= !ok || mode < 0;
        } else if (argv[i][0] == '-' || file)
            bad = 1;
        else
            file = argv[i];
    }
    if (bad || !file) {
        fprintf(stderr, "usage: %s [-o DIR] [-c CARD.IMG] [-f HZ MODE] SCRIPT\n", app_def.name);
        return 2;
    }
    setvbuf(stdout, 0, _IOLBF, 0);
    sim_fb = mmap((void *)RAM_FB, LCD_W * LCD_H * 2, PROT_READ | PROT_WRITE,
                  MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE, -1, 0);
    if (sim_fb != (void *)RAM_FB) {
        fprintf(stderr, "sim: the screen's memory at 0x%08lx is taken\n", (unsigned long)RAM_FB);
        return 1;
    }
    if (card && card_read(card))
        return 1;
    radio.volume = 100;
    radio.rf_gain = 255;
    radio.smeter = -1;
    radio_key.pitch = 600;

    launch_in_init(&in);
    in.source = LAUNCH_SRC_MENU;
    handover_put(HANDOVER, hz, mode + 1, 1, app_def.name, 1767268800u);
    handover_set_seq(HANDOVER, 77);
    launch_clear(LAUNCH_OUT(LAUNCH_BLOCK));
    launch_in_put(LAUNCH_IN(LAUNCH_BLOCK), 77, &in);
    kit_launch_take();
    if (app_def.shell)
        app_def.shell->start();
    if (app_def.start)
        app_def.start();
    card_open();
    if (app_def.shell)
        app_def.shell->card();
    if (app_def.card_ready)
        app_def.card_ready();
    lv_port_init();
    if (app_def.shell)
        app_def.shell->first(lv_screen_active());
    else if (app_def.gui_build)
        app_def.gui_build(lv_screen_active());
    radio_request(hz, mode);
    sim_run(500);
    stopped = script(file) != 0;
    if (card && card_write(card))
        stopped = 1;
    return stopped;
}
