/* What both simulators share (docs/SIMULATOR.md): ShackBox's (sim_main.c)
 * and a card app's (sim_app.c): the card made from a folder, the shots, the
 * scripts and the script lines that are neither's own. */
#define _GNU_SOURCE
int sim_hs_look(const char *what);      /* fake_hotspot.c */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include "FreeRTOS.h"
#include "task.h"
#include "board.h"
#include "gps.h"
#include "handover.h"
#include "host.h"
#include "launch.h"
#include "lib.h"
#include "lvgl.h"
#include "app_tiles.h"
#include "menu_nav.h"
#include "ontime.h"

void fake_ntp_why(int why);             /* fake_qso.c */
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "sim.h"
#include "ui_inject.h"
#include "world_map.h"

uint16_t *sim_fb;
char sim_out[512] = "sim/out";

/* @dir's files (its IC-705\ and the rest) and the repository's card/
 * WORLD.MAP on a FAT32 image made with mkfs.fat and mtools, as the host
 * tests make theirs (tests/test_fat.c); the card is in RAM (host.c's
 * sd_read, sd_write) and nothing goes back to the folder */
static uint8_t *card_image;
static long card_size;

/* SIM_CARD_IMG=FILE: the card's image as the run left it, for a test that
 * looks at what was written */
static void card_keep(void)
{
    FILE *f = fopen(getenv("SIM_CARD_IMG"), "wb");

    if (f) {
        fwrite(card_image, 1, (size_t)card_size, f);
        fclose(f);
    }
}

void sim_card_load(const char *dir, const char *root)
{
    char img[] = "/tmp/shackbox-sim-XXXXXX", cmd[2048];
    int fd;
    uint8_t *image = 0;
    long size = 0;
    FILE *f;

    /* "-c none": boot with no card at all (the slot empty), so the start
     * code, the settings and every app meet a missing card from the first
     * read. sd_init then says E_NOCARD (sim/fake_hw.c). */
    if (dir && same_text(dir, "none")) {
        sim_card_present(0);
        return;
    }
    fd = mkstemp(img);
    if (fd < 0)
        return;
    close(fd);
    snprintf(cmd, sizeof cmd,
             "rm -f %s && mkfs.fat -C -F 32 -s 1 %s 66000 >/dev/null && export MTOOLS_SKIP_CHECK=1 && "
             "mmd -i %s ::%s && (cd '%s' 2>/dev/null && [ -n \"$(ls -A)\" ] && mcopy -s -i %s * :: || true) && "
             "(mdir -i %s ::%s/%s >/dev/null 2>&1 || mcopy -i %s '%s/card/%s' ::%s/ 2>/dev/null || true)",
             img, img, img, SDP_OLD_HOME, dir, img, img, SDP_OLD_HOME, WMAP_FILE, img, root, WMAP_FILE, SDP_OLD_HOME);
    if (system(cmd) != 0 || !(f = fopen(img, "rb"))) {
        fprintf(stderr, "sim: no card (mkfs.fat and mtools make it: apt install dosfstools mtools)\n");
        unlink(img);
        return;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (size > 0 && (image = malloc((size_t)size)) && fread(image, 1, (size_t)size, f) == (size_t)size) {
        host_card(image, (uint32_t)size);
        card_image = image;
        card_size = size;
        if (getenv("SIM_CARD_IMG"))
            atexit(card_keep);
        sim_card_present(1);
    }
    fclose(f);
    unlink(img);
}

/* remote_task.h: the program again; the simulator only says so */
void remote_task_restart(void)
{
    printf("restart asked\n");
}

/* MENU > TOOLS > APPS's START (app/apps.c): no BOOT.BIN here, so it
 * says so and stays, as the radio does when BOOT.BIN cannot be loaded.
 * What apps.c has just handed the app is said too, for the tests: the
 * page EXIT in it comes back to, and each of its arguments. */
struct handover sim_handover;
uint8_t sim_launch[LAUNCH_SIZE] __attribute__((aligned(4)));
void remote_task_run_app(const char *file)
{
    static struct launch_in in;
    struct handover h;

    int sub, back;

    printf("app %s asked\n", file);
    if (!handover_peek(HANDOVER, &h))
        return;
    back = app_tile_back(h.page, &sub); /* as main.c's way back reads it */
    printf("app %s back to %s\n", file, menu_nav_name_at((enum page)back, sub));
    if (launch_in_get(LAUNCH_IN(LAUNCH_BLOCK), handover_seq(&h), &in) != LAUNCH_OK)
        return;
    for (unsigned at = 0; at < in.args_len && at < sizeof in.args; at += strlen(in.args + at) + 1)
        printf("app %s argument %s\n", file, in.args + at);
}

/* the receive audio from a file (script line "audio FILE"): 16-bit
 * little-endian mono at 16 kHz, the feed's own rate, in place of the
 * made-up audio until it ends; 0 none */
static FILE *audio_file;

int16_t sim_next_sample(uint32_t i, int32_t utc)
{
    uint8_t b[2];

    if (audio_file) {
        if (fread(b, 1, 2, audio_file) == 2)
            return (int16_t)(b[0] | b[1] << 8);
        fclose(audio_file);
        audio_file = 0;
    }
    return sim_audio_sample(i, utc < 0 ? -1 : (int)(utc + i / 16));
}

int sim_shot(const char *name)
{
    char path[1024];

    lv_refr_now(0);
    if (name[0] == '/')
        snprintf(path, sizeof path, "%s", name);
    else
        snprintf(path, sizeof path, "%s/%s", sim_out, name);
    if (sim_png_write(path, sim_fb, LCD_W, LCD_H)) {
        fprintf(stderr, "sim: %s: %s\n", path, strerror(errno));
        return -1;
    }
    printf("shot %s\n", path);
    return 0;
}

int sim_split(char *s, char **argv, int max)
{
    int n = 0;

    while (*s && n < max) {
        while (*s == ' ' || *s == '\t')
            *s++ = 0;
        if (!*s)
            break;
        argv[n++] = s;
        while (*s && *s != ' ' && *s != '\t')
            s++;
    }
    return n;
}

/* "ui touch X Y MS": held for MS of the radio's time, as the panel would */
static int touch_held(char **argv)
{
    char line[64];

    snprintf(line, sizeof line, "touch down %s %s", argv[1], argv[2]);
    if (!ui_remote_input(line))
        return -1;
    sim_run((uint32_t)atoi(argv[3]));
    snprintf(line, sizeof line, "touch up %s %s", argv[1], argv[2]);
    ui_remote_input(line);
    return 0;
}

/* the repository: three up from src/build/sim/shackbox-sim */
void sim_root(char *root, size_t n)
{
    ssize_t k = readlink("/proc/self/exe", root, n - 1);

    if (k <= 0) {
        snprintf(root, n, ".");
        return;
    }
    root[k] = 0;
    for (int up = 0; up < 4; up++) {
        char *slash = strrchr(root, '/');

        if (slash)
            *slash = 0;
    }
}

void sim_mkdirs(const char *dir)
{
    char p[512];

    snprintf(p, sizeof p, "%s", dir);
    for (char *s = p + 1; *s; s++)
        if (*s == '/') {
            *s = 0;
            mkdir(p, 0755);
            *s = '/';
        }
    mkdir(p, 0755);
}

int sim_script(const char *file)
{
    char line[512];
    int n = 0, bad = 0;
    FILE *f = fopen(file, "r");

    if (!f) {
        fprintf(stderr, "sim: %s: %s\n", file, strerror(errno));
        return -1;
    }
    while (fgets(line, sizeof line, f)) {
        n++;
        if (sim_command(line)) {
            fprintf(stderr, "sim: %s:%d: stopped\n", file, n);
            bad = 1;
            break;
        }
    }
    fclose(f);
    return bad ? -1 : 0;
}

/* a script line that is neither program's own: 0, -1 (said why), or 1: not
 * one of these */
int sim_common(int argc, char **argv)
{
    if (same_text(argv[0], "wait") && argc == 2) {
        sim_run((uint32_t)atoi(argv[1]));
        return 0;
    }
    if (same_text(argv[0], "shot") && argc == 2)
        return sim_shot(argv[1]);
    if (same_text(argv[0], "fit") && argc == 1) {     /* fit: the layout now checked (fit.c) */
        sim_fit();
        return 0;
    }
    if (same_text(argv[0], "fit") && argc == 2 && same_text(argv[1], "text")) {     /* and texts cut off */
        sim_fit_text();
        return 0;
    }
    if (same_text(argv[0], "texts") && argc == 1) {   /* texts: what the screen says, a line each (fit.c) */
        sim_texts();
        return 0;
    }
    if (same_text(argv[0], "utc") && argc == 3) {     /* utc 2026-12-16 14:46:55 */
        struct tm tm = { 0 };

        if (sscanf(argv[1], "%d-%d-%d", &tm.tm_year, &tm.tm_mon, &tm.tm_mday) != 3 ||
            sscanf(argv[2], "%d:%d:%d", &tm.tm_hour, &tm.tm_min, &tm.tm_sec) != 3)
            goto usage;
        tm.tm_year -= 1900;
        tm.tm_mon -= 1;
        sim_set_utc((int64_t)timegm(&tm));
        sim_hw_poll();
        return 0;
    }
    if (same_text(argv[0], "pos") && argc == 3) {     /* pos 41.714 -72.727 */
        sim_set_position((int32_t)(atof(argv[1]) * 1e6), (int32_t)(atof(argv[2]) * 1e6));
        return 0;
    }
    if (same_text(argv[0], "fox") && (argc == 3 || argc == 2)) {     /* fox 41.716 -72.722, or fox off */
        if (argc == 3)
            sim_fox(1, atof(argv[1]), atof(argv[2]));
        else
            sim_fox(0, 0, 0);
        return 0;
    }
    if (same_text(argv[0], "gps") && argc == 2) {     /* gps off: no fix, no time; gps on */
        gps_set_on(same_text(argv[1], "on"));
        return 0;
    }
    /* time set 2026-12-16 14:46:55.000, time use 20, time clear, time: the
     * console's own (rtos/ontime.h), a PC's time as over the USB cable */
    if (same_text(argv[0], "time")) {
        if (ontime_cmd(argc - 1, argv + 1) == CMD_USAGE)
            goto usage;
        return 0;
    }
    /* ntp 2026-12-16 14:46:55.000 20: a server's answer, right to 20 ms;
     * ntp why 3: how the last question ended (app/qso_ntp.h) */
    if (same_text(argv[0], "ntp") && argc == 3 && same_text(argv[1], "why")) {
        fake_ntp_why(atoi(argv[2]));
        return 0;
    }
    if (same_text(argv[0], "ntp") && argc == 4) {
        int64_t t;

        if (ontime_parse(argv[1], argv[2], &t))
            goto usage;
        ontime_net_give(t, (uint32_t)atoi(argv[3]), (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS));
        return 0;
    }
    if (same_text(argv[0], "clockchip") && (argc == 2 || argc == 3)) {  /* clockchip ok [SECONDS from UTC]; lost; gone */
        int st = same_text(argv[1], "ok") ? 0 : same_text(argv[1], "lost") ? 1 : same_text(argv[1], "gone") ? 2 : -1;

        if (st < 0)
            goto usage;
        sim_clock_chip(st, argc == 3 ? atoi(argv[2]) : 0);
        return 0;
    }
    if (same_text(argv[0], "radio") && (argc == 2 || argc == 3)) {  /* radio 7074000 USB */
        static const char *const modes[RADIO_MODES] = {
            "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
            "DV", "DMR", "YSF", "P25", "M17", "NXDN48", "NXDN96", "RTTY-R", "FDV",
        };
        int mode = -1;

        for (int m = 0; argc == 3 && m < RADIO_MODES; m++)
            if (same_text(argv[2], modes[m]))
                mode = m;
        if (atol(argv[1]) <= 0 || (argc == 3 && mode < 0))
            goto usage;
        radio_request((uint32_t)atol(argv[1]), mode);
        sim_run(20);
        return 0;
    }
    if (same_text(argv[0], "scope") && (argc == 2 || argc == 3)) {  /* scope 1000 FIX */
        if (atoi(argv[1]) <= 0)
            goto usage;
        radio_want_scope_khz = atoi(argv[1]);
        if (argc == 3)
            radio_want_scope_fix = same_text(argv[2], "FIX");
        sim_run(20);
        return 0;
    }
    if (same_text(argv[0], "dvpic") && argc == 2) {       /* dvpic on|off: PICTURE's SEND, its frames thrown away */
        if (same_text(argv[1], "talk") || same_text(argv[1], "quiet"))  /* the PTT meanwhile */
            sim_dvpic_talk(same_text(argv[1], "talk"));
        else
            sim_dvpic(same_text(argv[1], "on"));
        return 0;
    }
    if (same_text(argv[0], "swrtrip") && argc == 1) {     /* the SWR trip's box (app/tx_box_ui.c); tx_guard itself not told */
        sim_swrtrip();
        return 0;
    }
    if (same_text(argv[0], "hotlook") && argc == 2)      /* hotlook dmr|failed|trying|three|off: DV GW's page, made up */
        return sim_hs_look(argv[1]);
    if (same_text(argv[0], "sending") && argc == 2) {     /* sending on|off|HZ: radio_tx.on, as a sender's; nothing transmits */
        radio_tx.hz = atol(argv[1]) > 0 ? (uint32_t)atol(argv[1]) : radio.hz;     /* HZ: elsewhere, as with DUP- */
        radio_tx.on = same_text(argv[1], "on") || atol(argv[1]) > 0;
        return 0;
    }
    if (same_text(argv[0], "audio") && argc == 2) {   /* audio pd120.raw, or audio off */
        if (audio_file)
            fclose(audio_file);
        audio_file = 0;
        if (same_text(argv[1], "off"))
            return 0;
        if (!(audio_file = fopen(argv[1], "rb"))) {
            fprintf(stderr, "sim: audio: %s not opened\n", argv[1]);
            return -1;
        }
        return 0;
    }
    if (same_text(argv[0], "echo")) {
        for (int i = 1; i < argc; i++)
            printf("%s%s", argv[i], i + 1 < argc ? " " : "\n");
        return 0;
    }
    /* "heap [TAG]": a line of what memory is in use now, for the soak tests
     * (tools/soak_pages.py, tools/soak_apps.py). rtos_free is the FreeRTOS
     * heap free (xPortGetFreeHeapSize, exact in the simulator: sim_rtos.c);
     * lv_used/lv_free the LVGL pool (its own allocator, lv_mem_monitor), so
     * a screen, object or timer left behind shows; lv_timers the running
     * LVGL timers, a classic thing to leave behind. Returns to the same
     * line after a page or app is closed when nothing leaked. */
    if (same_text(argv[0], "heap")) {
        lv_mem_monitor_t mon;
        unsigned long timers = 0;
        lv_timer_t *t = lv_timer_get_next(0);

        lv_mem_monitor(&mon);
        while (t) {
            timers++;
            t = lv_timer_get_next(t);
        }
        printf("heap %s: rtos_free %lu lv_used %lu lv_free %lu lv_timers %lu\n",
               argc >= 2 ? argv[1] : "-", (unsigned long)xPortGetFreeHeapSize(),
               (unsigned long)(mon.total_size - mon.free_size), (unsigned long)mon.free_size, timers);
        return 0;
    }
    if (same_text(argv[0], "ui") && argc == 5 && same_text(argv[1], "touch") &&
        (same_text(argv[2], "down") || same_text(argv[2], "move") || same_text(argv[2], "up"))) {   /* a finger that stays: a picture meanwhile */
        char b[40];

        snprintf(b, sizeof b, "touch %s %s %s", argv[2], argv[3], argv[4]);
        return ui_remote_input(b) ? 0 : -1;
    }
    if (same_text(argv[0], "ui") && argc == 5 && same_text(argv[1], "touch"))
        return touch_held(argv + 1) ? (fprintf(stderr, "sim: ui touch X Y MS: X, Y on the screen\n"), -1) : 0;
    if (same_text(argv[0], "ui") && argc == 4 && same_text(argv[1], "key")) {      /* held for MS of the radio's time */
        if (!ui_inject_key(argv[2], 1))
            return -1;
        sim_run((uint32_t)atoi(argv[3]));
        return ui_inject_key(argv[2], 0) ? 0 : -1;
    }
    /* an SD card fault (tools/test_sim_card_faults.py) and the soak tests'
     * pull-and-reinsert (tools/soak_apps.py): one handler for both. The card
     * image in RAM is kept across "out", so the same files come back on
     * "in", which remounts as the remote task does (card_open, sdp_start). */
    if (same_text(argv[0], "card") && argc == 2) {    /* an SD card fault (tools/test_sim_card_faults.py) */
        if (same_text(argv[1], "out")) {              /* the card pulled out: gone, so every read and write fails too */
            host_card_all_read_fail(1);
            host_card_all_write_fail(1);
            sim_card_present(0);
            return 0;
        }
        if (same_text(argv[1], "in")) {               /* a card put back in, well, and remounted */
            host_card_all_read_fail(0);
            host_card_all_write_fail(0);
            sim_card_present(1);
            card_open();
            sdp_start();
            return 0;
        }
        if (same_text(argv[1], "writefail")) {        /* a full, write-protected or dying card: writes fail */
            host_card_all_write_fail(1);
            return 0;
        }
        if (same_text(argv[1], "readfail")) {         /* a card gone bad: reads fail */
            host_card_all_read_fail(1);
            return 0;
        }
        if (same_text(argv[1], "ok")) {               /* the faults cleared, the card well again */
            host_card_all_write_fail(0);
            host_card_all_read_fail(0);
            sim_card_present(1);
            return 0;
        }
        fprintf(stderr, "sim: card out|in|writefail|readfail|ok\n");
        return -1;
    }
    return 1;
usage:
    fprintf(stderr, "sim: not understood: %s (docs/SIMULATOR.md, Scripts)\n", argv[0]);
    return -1;
}

/* no card or console work to wait for here */
int remote_may_leave(const char *what) { return 1; }

int sim_card_lang;

void sim_choose_lang(void)
{
    struct settings s;

    if (!sim_card_lang)
        return;
    settings_get(&s);
    s.lang_card = LANG_SAVED_CARD;
    settings_set(&s);
}
