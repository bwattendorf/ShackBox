/* "ui": what the screen shows (ui_cmd.h). In the remote task.
 *
 *   ui main | debug         the radio's screen, the debugging one
 *   ui demo | nodemo        made-up scope data, for screenshots
 *   ui reload [NAME]        the layout from \IC-705\NAME (LAYOUT.JSN)
 *   ui default              the built-in layout (src/ui/layout/main.jsonc)
 *   ui warn                 the PA protection's bubble, 5 s, made-up figures
 *   ui page                 the MENU page open (its name, as its title)
 *   ui open [NAME]          that page opened, from anywhere (no NAME: the names)
 *
 * At start-up \SHACKBOX\CONFIG\LAYOUT.JSN, if the card has one, replaces the
 * built-in layout; a file with mistakes leaves it, and says why on the
 * screen and in "log". */
#define LOG_TAG "ui"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "layout.h"
#include "lib.h"
#include "dsp.h"
#include "flash_wait.h"
#include "pins.h"
#include "power.h"
#include "sublink.h"
#include "log.h"
#include "ui_cmd.h"
#include "ui_inject.h"
#include "call_rx.h"
#include "ids.h"
#include "ids_make.h"
#include "stn_card.h"
#include "stn_ui.h"
#include "qso_entry.h"
#include "cp_card.h"
#include "dig_cfg2.h"
#include "aprs_map_card.h"
#include "duplex.h"
#include "cp_tune.h"
#include "tx_guard.h"
#include "mod_in.h"
#include "ssb_rx.h"
#include "dprs_tx.h"
#include "xvert_run.h"
#include "settings.h"
#include "board.h"
#include "adc.h"
#include "dials.h"
#include "keys.h"
#include "call_log.h"
#include "call_alert_ui.h"
#include "call_ui.h"
#include "menu_ui.h"
#include "popup.h"
#include "voc_cmd.h"
#include "hotspot.h"
#include "nt.h"
#include "as_run.h"
#include "el_run.h"
#include "radio.h"
#include "cw_key.h"
#include "radio_region.h"
#include "radio_ui.h"
#include "refcal.h"
#include "meters.h"
#include "watchdog.h"
#include "ft8_tx.h"
#include "gen_tx.h"
#include "pkt_link.h"
#include "dv_tx_cmd.h"
#include "autoid_rx.h"
#include "wifi.h"
#include "replay.h"
#include "app_cmd.h"
#include "band_cmd.h"
#include "scan_cmd.h"
#include "pskrep.h"
#include "heard_run.h"
#include "lookup_net.h"
#ifdef SBX_UPDATE
#include "update_cmd.h"
#endif
#include "../modes/rds.h"     /* (no -Imodes here: not the VFP's) */
#include "sd_paths.h"

volatile int ui_request;
volatile int ui_layout_state;
char *volatile ui_layout_text;          /* from the heap while WANTED (ui_cmd.h) */
char ui_layout_result[96];

/* \IC-705\@name into a block from the heap (ui_layout_text), then asks
 * the gui task for it; 0 if asked, else an error code (E_BUSY: the last
 * one not built yet; E_NOMEM: no room in the heap for it now) */
static int ask_file(const char *name)
{
    uint32_t dir, cluster, size, room;
    char *t;
    int r;

    if (!ic705_dir && (r = card_open()))
        return r;
    dir = ic705_dir;
    /* LAYOUT.JSN where it is (sd_paths.h); another file in \IC-705, as the console's ls */
    if (!strcmp(name, LAYOUT_FILE) && (r = sdp_file_dir(SDF_LAYOUT, &dir)))
        return r;
    if ((r = fat_find_in(dir, name, 0, &cluster, &size)))
        return r;
    if (size > UI_LAYOUT_MAX_TEXT)
        return E_TOOBIG;
    if (!size)
        return E_EMPTY;
    if (ui_layout_state == UI_LAYOUT_WANTED)
        return E_BUSY;                  /* the gui task has the last one */
    room = (size + 511) / 512 * 512;    /* fat_load reads whole sectors */
    if (!heap_room(room + 1) || !(t = pvPortMalloc(room + 1)))
        return E_NOMEM;
    if ((r = fat_load(cluster, size, (uint8_t *)t, room))) {
        vPortFree(t);
        return r;
    }
    t[size] = 0;
    ui_layout_text = t;
    __asm__ volatile("" ::: "memory");  /* the text in place before the flag */
    ui_layout_state = UI_LAYOUT_WANTED;
    return 0;
}

/* the names "ui open" takes, a line of a few at a time (say() takes 160) */
static void say_page_names(void)
{
    char line[120];
    int n = 0;

    line[0] = 0;
    for (int i = 0; menu_nav_open_name(i); i++) {
        const char *name = menu_nav_open_name(i);

        if (n && n + (int)strlen(name) + 2 >= (int)sizeof line) {
            say("%s\n", line);
            n = 0;
        }
        n += format(line + n, (int)sizeof line - n, "%s%s", n ? ", " : "", name);
    }
    say("%s\n", line);
}

/* "ui open NAME": the page called NAME opened, as a touch on its tile
 * would (menu_nav_find, menu_ui_ask), popups over it closed; nothing on
 * it pressed, no setting changed. "ui open": the names. */
static int cmd_open(int argc, char **argv)
{
    char name[40];
    int n = 0, sub;
    enum page p;

    if (argc < 2) {
        say_page_names();
        return CMD_OK;
    }
    name[0] = 0;
    for (int i = 1; i < argc && n < (int)sizeof name - 1; i++)  /* "ui open DV GW": the words again */
        n += format(name + n, (int)sizeof name - n, "%s%s", i > 1 ? " " : "", argv[i]);
    p = menu_nav_find(name, &sub);
    if (p == P_NONE) {
        say("unknown page; pages:\n");
        say_page_names();
        return CMD_OK;
    }
    menu_ui_ask(p, sub);
    say("ok\n");
    return CMD_OK;
}

static int cmd_ui(int argc, char **argv)
{
    static const char *const names[] = { 0, "main", "debug", "demo", "nodemo", "history", "dvdash" };
    int r;

    if (same_text(argv[0], "touch") || same_text(argv[0], "key") || same_text(argv[0], "dial")) {
        if (!ui_inject_cmd(argc, argv))     /* lib/ui_inject.c, shared with the card apps */
            return CMD_USAGE;
        say("ok\n");
        return CMD_OK;
    }
    if (same_text(argv[0], "page") && argc == 1) {    /* what is open, for tests */
        say("page %s%s\n", menu_ui_page(), ui_popup_is_open() ? ", popup" : "");
        return CMD_OK;
    }
    if (same_text(argv[0], "open"))                     /* a page by its name, for tests */
        return cmd_open(argc, argv);
    if (same_text(argv[0], "warn")) {
        radio_ui_warn_test = 1;
        say("ok\n");
        return CMD_OK;
    }
    for (int i = 1; i < (int)(sizeof names / sizeof names[0]); i++)
        if (same_text(argv[0], names[i])) {
            ui_request = i;
            say("ok\n");
            return CMD_OK;
        }
    if (!same_text(argv[0], "reload") && !same_text(argv[0], "default"))
        return CMD_USAGE;
    if (ui_layout_state == UI_LAYOUT_WANTED) {
        say("busy: the last layout is not built yet\n");
        return CMD_OK;
    }
    if (same_text(argv[0], "default")) {
        ui_layout_text = 0;
        __asm__ volatile("" ::: "memory");
        ui_layout_state = UI_LAYOUT_WANTED;
    } else if ((r = ask_file(argc > 1 ? argv[1] : LAYOUT_FILE))) {
        fail("%s: %s", argc > 1 ? argv[1] : LAYOUT_FILE, error_name(r));
        return CMD_OK;
    }
    /* the gui task takes it within 100 ms, and building takes some 10 */
    for (int i = 0; i < 200 && ui_layout_state == UI_LAYOUT_WANTED; i++)
        vTaskDelay(pdMS_TO_TICKS(10));
    if (ui_layout_state == UI_LAYOUT_WANTED)
        say("asked; the gui task has not answered yet\n");
    else
        say("%s\n", ui_layout_result);
    return CMD_OK;
}

/* "band [NAME|FREQ]": the frequency now; a band key or a frequency
 * tuned (band_cmd.h: the dashboard's band buttons), refused while
 * transmitting. Every console link is the operator's own: USB, TCP 7050
 * with its password, the web page after its login (no password: closed) */
static int cmd_band(int argc, char **argv)
{
    struct band_cmd_radio r = { radio_ui_band_named, radio_can_tune, radio_tx.on || gen_tx_now() != 0 };
    uint32_t v = 0;
    int res;

    if (!argc) {
        say("%lu Hz\n", (unsigned long)radio.hz);
        return CMD_OK;
    }
    res = band_cmd(argv[0], &r, &v);
    if (res == BANDC_KEY)
        radio_ui_band_go((int)v);
    else if (res == BANDC_HZ)
        radio_request(v, -1);           /* as F-INP: the mode kept */
    if (res == BANDC_KEY || res == BANDC_HZ)
        LOGI("band %s from the console", argv[0]);
    say("%s\n", band_cmd_text(res));
    return CMD_OK;
}

/* "call": the digital voice call now (or the last), from the DSP;
 * "call show OFF|LINE|CARD": how the screen shows it (FUNC's CALL) */
static int cmd_call(int argc, char **argv)
{
    static const char *const fields[CALL_T_N] = { 0, "src", "dst", "sfx", "rpt1", "rpt2", "msg", "alias" };
    struct call c;
    uint32_t s = 0;

    if (argc >= 2 && same_text(argv[0], "show")) {
        for (int v = 0; v < CALL_SHOW_N; v++)
            if (same_text(argv[1], call_ui_show_name(v))) {
                call_ui_set_show(v);
                say("ok\n");
                return CMD_OK;
            }
        return CMD_USAGE;
    }
    if (argc)
        return CMD_USAGE;
    for (int i = 0; i < 10 && !(s = call_rx_get(&c)); i++)
        vTaskDelay(1);
    if (!s) {
        say("busy\n");
        return CMD_OK;
    }
    say("call: %s, mode %02X, %u ms, since %u ms\n", c.active ? "active" : "over", c.mode,
        (unsigned)(c.last_ms - c.start_ms), (unsigned)(xTaskGetTickCount() * portTICK_PERIOD_MS - c.last_ms));
    if (c.have_ids)
        say("ids: %u -> %u%s%s%s, x %u %u\n", (unsigned)c.src, (unsigned)c.dst, c.flags & CALL_GROUP ? " group" : "",
            c.flags & CALL_ALL ? " all" : "", c.flags & CALL_CRYPT ? " encrypted" : "", c.x1, c.x2);
    for (int f = 1; f < CALL_T_N; f++)
        if (c.text[f][0])
            say("%s: \"%s\"\n", fields[f], c.text[f]);
    say("words %u, messages %u, bad %u, lost %u, calls %u\n", (unsigned)call_rx_stats.words,
        (unsigned)call_rx_stats.messages, (unsigned)call_rx_stats.bad, (unsigned)call_rx_stats.lost,
        (unsigned)call_rx_stats.calls);
    say("show %s; history %d calls\n", call_ui_show_name(call_ui_show()), call_log_count());
    call_alert_say();
    return CMD_OK;
}

/* "ids [ID|make|stop]": the ID database, or one ID looked up in it (commands
 * run in the remote task, the card's owner, so the lookup is done here and
 * now); "make" makes it from USER.CSV, as the hotspot page's MAKE (ids_make.h) */
static int cmd_ids(int argc, char **argv)
{
    struct ids_info in;
    uint32_t id;
    int ok, r;

    if (argc < 1) {
        struct ids_make_status s;

        ids_report();
        ids_make_get(&s);
        if (s.state)
            say("%s from %s: %s %d%%, %lu records, %lu lines passed over, %lu without a place, why %d\n", IDS_FILE, IDS_CSV,
                s.state == IDM_BUSY ? "at" : s.state == IDM_DONE ? "made" : s.state == IDM_STOPPED ? "stopped" : "not made",
                s.pct, (unsigned long)s.records, (unsigned long)s.skipped, (unsigned long)s.unplaced, s.why);
        cp_card_report();               /* CODEPLUG.BIN, which takes IDS.BIN's place when it has people */
        return CMD_OK;
    }
    if (same_text(argv[0], "make") || same_text(argv[0], "stop")) {
        if (same_text(argv[0], "make"))
            ids_make_start();
        else
            ids_make_stop();
        return CMD_OK;                  /* "ids" says how far it is */
    }
    id = parse_number(argv[0], 10, &ok);
    if (!ok)
        return CMD_USAGE;
    ids_want(id);
    ids_poll();
    r = ids_get(id, &in);
    if (r > 0)
        say("%u: %s, %s, %s, %s, %s\n", (unsigned)id, in.callsign, in.name, in.city, in.state, in.country);
    else
        say("%u: %s\n", (unsigned)id, r ? "not looked up" : "not found");
    return CMD_OK;
}

/* "stn CALL|ID": one station as every page sees it (stn_card.h), each part
 * with its source; reads the card, sends nothing */
static int cmd_stn(int argc, char **argv)
{
    static const char *const src[] = { "-", "sent", "code plug contact", "code plug", IDS_FILE, STATIONS_FILE,
                                       "saved online answer", "prefix" };
    static const char *const st[] = { "not looked at", "found", "not in it", "no file", "damaged", "needs its ID",
                                      "no card", "no memory", "not in this build", "being checked" };
    static const char *const what[STN_F_N] = { "code plug", IDS_FILE, STATIONS_FILE, "saved online answers", "logs" };
    struct stn_q q;
    struct stn_info i;
    int ok, turns = 0;

    if (argc < 1) {
        stn_card_report();
        return CMD_OK;
    }
    if (same_text(argv[0], "page")) {
        stn_ui_say();
        return CMD_OK;
    }
    memset(&q, 0, sizeof q);
    q.id = parse_number(argv[0], 10, &ok);
    if (ok)
        q.id_kind = STN_ID_DMR;
    else
        format(q.call, sizeof q.call, "%s", argv[0]);
    while (!stn_ask(&q, STN_ASK_LOGS, &i) && turns++ < 5000) {     /* this is the card's owner: its turns here */
        ids_poll();
        stn_card_poll();
    }
    if (!i.call[0] && !q.id) {
        say("%s: not a callsign or an ID\n", argv[0]);
        return CMD_OK;
    }
    say("%s: %s (%s); %s, %s (%s); %s (%s)\n", i.call[0] ? i.call : argv[0], i.name, src[i.name_from.src], i.city,
        i.state, src[i.place_from.src], i.country, src[i.country_from.src]);
    if (i.has_pos)
        say("  at %ld, %ld millionths of a degree%s%s (%s)\n", (long)i.lat_e6, (long)i.lon_e6,
            i.approx ? ", approximate" : "", i.home ? ", its home" : "", src[i.pos_from.src]);
    say("  DMR %lu, NXDN %lu, P25 %lu; %u logged contacts, the last %lu\n", (unsigned long)i.dmr[0],
        (unsigned long)i.nxdn, (unsigned long)i.p25, i.past.n, (unsigned long)i.past.last.date);
    for (int k = 0; k < STN_F_N; k++)
        say("  %s: %s\n", what[k], st[i.st[k]]);
    return CMD_OK;
}

/* "qso [offer [CALL]|page]": the one-touch entry card (app/qso_entry.c).
 * "offer": open it, filled from the radio now (and a CALL if given), as a
 * page's LOG key would, so the screen test can shoot it; it saves a contact
 * and keys nothing. "page" (or no word): the card on show, a line a field. */
static int cmd_qso(int argc, char **argv)
{
    if (argc >= 1 && same_text(argv[0], "offer")) {
        struct qso_draft d;

        qso_draft_init(&d);
        if (argc >= 2)
            format(d.call, sizeof d.call, "%s", argv[1]);
        say(qso_entry_ask(&d) ? "ok\n" : "busy: ask again\n");  /* opened by the GUI task */
        return CMD_OK;
    }
    if (argc >= 1 && same_text(argv[0], "close")) {
        say(qso_entry_ask(0) ? "ok\n" : "busy: ask again\n");
        return CMD_OK;
    }
    qso_entry_say();
    return CMD_OK;
}

/* "aprs [set ssid|path|symbol|comment VALUE]": the APRS beacon's words
 * (dig_cfg2.h, saved in the settings): the call's SSID, the path, the
 * symbol and the comment, each from a fixed list or checked, refused not
 * clamped. Set from the USB console only. Only what a beacon says: none of
 * it sends one, or changes Transmit, the power cap or the beacon's lock */
static int cmd_aprs(int argc, char **argv)
{
    struct dig_cfg2 c;

    dig_cfg2_load(&c);
    if (argc >= 1 && same_text(argv[0], "set")) {
        char text[DIG_CFG2_COMMENT_MAX + 2];
        int n = 0, r;

        if (argc < 3)
            return CMD_USAGE;
        for (int i = 2; i < argc; i++)  /* a comment's words, one space between */
            n += format(text + n, sizeof text - n, "%s%s", i > 2 ? " " : "", argv[i]);
        if (n >= (int)sizeof text - 1) {
            say("aprs set: refused, more than %d characters (nothing changed)\n", DIG_CFG2_COMMENT_MAX);
            return CMD_OK;
        }
        if (!remote_local()) {
            say("aprs set: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
            return CMD_OK;
        }
        r = dig_cfg2_aprs_set(&c, argv[1], text);
        if (r == DIG_CFG2_SET_NONAME)
            return CMD_USAGE;
        if (r) {
            say("aprs set %s: refused (nothing changed)\n", argv[1]);
            return CMD_OK;
        }
        dig_cfg2_store(&c);
    } else if (argc >= 1 && same_text(argv[0], "map")) {
        int on;

        if (argc < 2 || (!same_text(argv[1], "on") && !same_text(argv[1], "off")))
            return CMD_USAGE;
        on = same_text(argv[1], "on");
        aprs_map_first_set(on);         /* saved; receive only, nothing keys */
        say("The APRS page opens on: %s\n", on ? "the map" : "the list");
        return CMD_OK;
    } else if (argc) {
        return CMD_USAGE;
    }
    say("The APRS page opens on: %s (aprs map on|off)\n", aprs_map_first() ? "the map" : "the list");
    say("APRS beacon: SSID %d (when the call has none; 0 none), path %s, symbol %s (%s), comment \"%s\"\n",
        c.aprs.ssid, dig_cfg2_aprs_path(c.aprs.path_i), dig_cfg2_aprs_symbol(c.aprs.sym_i),
        dig_cfg2_aprs_symbol_name(c.aprs.sym_i), c.aprs.comment);
    say("  paths:");
    for (int i = 0; i < DIG_CFG2_APRS_PATHS; i++)
        say(" %d %s", i + 1, dig_cfg2_aprs_path(i));
    say("\n  symbols:");
    for (int i = 0; i < DIG_CFG2_APRS_SYMS; i++)
        say(" %d %s %s", i + 1, dig_cfg2_aprs_symbol_name(i), dig_cfg2_aprs_symbol(i));
    say("\n  call and position: SET > My Station (the FT8 call) and the GPS; sending: the APRS page\n");
    return CMD_OK;
}

/* a command's change of a setting a code plug channel has of its own, not
 * made: a pick or a leaving since the command began, or one under way, would
 * have gone over it (cp_tune_tone, cp_tune_dup) */
static int not_kept(const char *what)
{
    say("%s: NOT changed: a code plug channel is being set or left; enter it again\n", what);
    return CMD_OK;
}

/* "dup [simplex|-|+|offset BAND KHZ|auto on|off|default|rev]": FM/DV
 * repeater duplex (drivers/duplex.h): the direction, each band's offset,
 * the Auto Repeater; rev listens on the input (tunes). Set from
 * the USB console only; saved in the settings (bytes 876..887). Only
 * where a key-up would transmit: none of it keys, or changes Transmit, the
 * power cap or the band plan, which judges that frequency (tx_guard_freq) */
static int cmd_dup(int argc, char **argv)
{
    unsigned now = cp_tune_now();       /* before anything is read */
    uint32_t hz = radio_want_hz ? radio_want_hz : radio.hz;
    int mode = radio.mode, from_auto = 0, dir, r;
    uint32_t off, tx;

    if (argc && !remote_local()) {
        say("dup: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
        return CMD_OK;
    }
    if (argc == 1 && same_text(argv[0], "rev")) {
        uint32_t to;

        if (duplex_reverse(mode, hz, &to, &dir) < 0) {
            say("dup rev: refused, not in duplex here (or the input leaves the band, or a code plug channel: hold XFC)\n");
            return CMD_OK;
        }
        if (cp_tune_dup_rev(mode, to, dir, now)) {
            return not_kept("dup rev");
        }
        say("dup rev: listening on %lu.%06lu MHz, %s (\"dup rev\" again: back)\n",
            (unsigned long)(to / 1000000), (unsigned long)(to % 1000000), duplex_name(dir));
        hz = to;
    } else if (argc) {
        if (cp_tune_dup(argc, argv, now, &r)) {
            return not_kept("dup");
        }
        if (r == DUP_CMD_USAGE)
            return CMD_USAGE;
        if (r == DUP_CMD_REFUSED) {
            say("dup: refused (nothing changed): offset BAND is 10m, 6m, 2m or 70cm; KHZ 0 (the default) or "
                "1..%lu, %lu, %lu, %lu\n",
                (unsigned long)(duplex_offset_max(DUP_BAND_10M) / 1000), (unsigned long)(duplex_offset_max(DUP_BAND_6M) / 1000),
                (unsigned long)(duplex_offset_max(DUP_BAND_2M) / 1000), (unsigned long)(duplex_offset_max(DUP_BAND_70CM) / 1000));
            return CMD_OK;
        }
    }
    say("Duplex: %s; Auto Repeater %s (%s)\n", duplex_name(duplex_get()),
        duplex_auto_on() ? "ON" : "OFF", duplex_auto_setting() == DUP_AUTO_DEFAULT ? "default" : "set");
    say("  offsets:");
    for (int b = 0; b < DUP_BANDS; b++)
        say(" %s %lu kHz", duplex_band_name(b), (unsigned long)(duplex_offset(b) / 1000));
    say("\n");
    dir = duplex_dir_at(mode, hz, &from_auto);
    off = dir == DUP_SIMPLEX ? 0 : duplex_offset_at(hz);    /* a code plug channel's own there */
    tx = dir == DUP_MINUS ? hz - off : hz + off;        /* shown only: radio.c's key-up plans its own */
    say("  here (%lu.%06lu MHz): %s%s, the mic would transmit on %lu.%06lu MHz: %s\n",
        (unsigned long)(hz / 1000000), (unsigned long)(hz % 1000000), duplex_name(dir),
        from_auto ? " (Auto Repeater)" : "", (unsigned long)(tx / 1000000), (unsigned long)(tx % 1000000),
        tx_guard_why_text(tx_guard_freq(tx, mode, 0)));
    say("  FM and DV voice only (mic, BT, the web PTT, voice memories, DTMF); data and CW stay simplex\n");
    return CMD_OK;
}

/* "refcal": the reference's calibration (refcal.h) */
static int cmd_refcal(int argc, char **argv)
{
    if (argc && same_text(argv[0], "start")) {
        refcal_start();
    } else if (argc && same_text(argv[0], "stop")) {
        refcal_stop();
    } else if (argc && same_text(argv[0], "meas")) {
        refcal_measure();               /* about 15 s: "refcal" then shows it (the
                                           remote task must not wait: the watchdog) */
    } else if (argc) {
        return CMD_USAGE;
    }
    say("state %d, %s; at %lu Hz, trim %03x\n", refcal.state, refcal.msg, (unsigned long)radio.hz, radio_ref);
    if (refcal.have)
        say("carrier %d mHz, %d ppb, SNR %d dB; lines -200 %d, -100 %d, +100 %d, +200 %d dB\n",
            refcal.off_mhz, refcal.err_ppb, refcal.snr_db,
            refcal.line_db[0], refcal.line_db[1], refcal.line_db[2], refcal.line_db[3]);
    return CMD_OK;
}

/* "smeter": the S-meter now, the DSP's field and as the screen has it */
/* key [S]: the KEY jack's two ladders for S seconds (default 10), printed when
 * they change: AN4 = tip (dot, straight key), AN5 = ring (dash); the
 * watchdog fed (this is the remote task) */
static int cmd_key(int argc, char **argv)
{
    int ok = 1, s = argc ? (int)parse_number(argv[0], 10, &ok) : 10;
    unsigned d0 = 9999, h0 = 9999;
    TickType_t end;

    if (argc > 1 || !ok || s < 1 || s > 120)
        return CMD_USAGE;
    end = xTaskGetTickCount() + pdMS_TO_TICKS(s * 1000);
    while ((int)(end - xTaskGetTickCount()) > 0) {
        unsigned d = adc_read(4), h = adc_read(5);

        if (d + 8 < d0 || d > d0 + 8 || h + 8 < h0 || h > h0 + 8) {
            say("dot %4u  dash %4u\n", d, h);
            d0 = d;
            h0 = h;
        }
        watchdog_feed();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    return CMD_OK;
}

/* "keyer": the CW keyer's settings (radio.c radio_key; not saved: the
 * KEYER SET page saves them); "keyer NAME V" sets one */
static int cmd_keyer(int argc, char **argv)
{
    static const char *const types[] = { "elec", "bug", "straight" };
    struct radio_keyer *k = &radio_key;
    int ok = 1, v = argc == 2 ? (int)parse_number(argv[1], 10, &ok) : 0;

    if (argc == 2) {
        if (same_text(argv[0], "type")) {
            for (v = 0; v < 3 && !same_text(argv[1], types[v]); v++)
                ;
            if (v == 3)
                return CMD_USAGE;
            k->type = v;
        } else if (same_text(argv[0], "mode") && (same_text(argv[1], "a") || same_text(argv[1], "b")))
            k->iambic_a = same_text(argv[1], "a");
        else if (same_text(argv[0], "rev") || same_text(argv[0], "bkin")) {
            v = same_text(argv[1], "on");
            if (!v && !same_text(argv[1], "off"))
                return CMD_USAGE;
            if (same_text(argv[0], "rev"))
                k->reverse = v;
            else
                k->bkin = v;
        } else if (!ok)
            return CMD_USAGE;
        else if (same_text(argv[0], "wpm") && v >= CW_KEY_WPM_MIN && v <= CW_KEY_WPM_MAX)
            k->wpm = v;
        else if (same_text(argv[0], "pitch") && v >= 300 && v <= 900)
            k->pitch = v;
        else if (same_text(argv[0], "ratio") && v >= 28 && v <= 45)
            k->ratio10 = v;
        else if (same_text(argv[0], "rise") && v >= 2 && v <= 8)
            k->rise_ms = v;
        else if (same_text(argv[0], "side") && v >= 0 && v <= 100)
            k->side = v;
        else if (same_text(argv[0], "delay") && v >= 20 && v <= 130)
            k->delay10 = v;
        else
            return CMD_USAGE;
    } else if (argc) {
        return CMD_USAGE;
    }
    say("%s, %s, iambic %c, %d WPM, %d Hz, dash 1:%d.%d, rise %d ms, side tone %d%%, BK-IN %s delay %d.%d; "
        "paddle %d\n", types[k->type], k->reverse ? "reversed" : "normal", k->iambic_a ? 'A' : 'B', k->wpm,
        k->pitch, k->ratio10 / 10, k->ratio10 % 10, k->rise_ms, k->side, k->bkin ? "on" : "off",
        k->delay10 / 10, k->delay10 % 10, radio_key_paddle);
    return CMD_OK;
}

/* "smeter [S]": with S (1..60), the field read every 20 ms for S seconds,
 * its least, average and most, to compare a noise floor between modes,
 * filters and FPGAs (the DSP sends a reading about every 10 ms) */
static int cmd_smeter(int argc, char **argv)
{
    int ok = 1, s = argc ? (int)parse_number(argv[0], 10, &ok) : 0;
    int m = radio.smeter, lo = 0, hi = 0;
    struct meters_stat st;
    TickType_t end;

    if (argc > 1 || !ok || (argc && (s < 1 || s > 60)))
        return CMD_USAGE;
    if (!radio.rx || m < 0) {
        say("no S-meter (receiver not up)\n");
        return CMD_OK;
    }
    if (!radio_rx_passband(&lo, &hi))
        lo = hi = 0;
    say("field %03x, S %d, %d dB over S9; band %d, preamp %d, %lu Hz; mode %d, passband %d Hz, %s FPGA\n",
        m, radio_smeter_scaled(m), radio_smeter_db(m), radio.band, radio.preamp, (unsigned long)radio.hz,
        radio.mode, hi - lo, radio_fpga_ours ? "Open705's" : "stock's");
    if (!s)
        return CMD_OK;
    meters_stat_reset(&st);
    end = xTaskGetTickCount() + pdMS_TO_TICKS(s * 1000);
    while ((int)(end - xTaskGetTickCount()) > 0) {
        meters_stat_feed(&st, radio.smeter);
        watchdog_feed();
        vTaskDelay(pdMS_TO_TICKS(20));
    }
    if (!st.n) {
        say("no readings in %d s\n", s);
        return CMD_OK;
    }
    m = meters_stat_avg(&st);
    say("%d readings in %d s: field least %03x, average %03x, most %03x; dB over S9 %d, %d, %d\n",
        st.n, s, st.min, m, st.max, radio_smeter_db(st.min), radio_smeter_db(m), radio_smeter_db(st.max));
    return CMD_OK;
}

/* "autoid": the mode detector behind the scope's mode labels (autoid_rx.h) */
static int cmd_autoid(int argc, char **argv)
{
    static const char *const run[] = { "run", "off", "hidden (a page over the scope)", "not in this mode",
                                       "paused (FT8, FT4 or WSPR has the work area)" };
    struct autoid_rx_status s;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    autoid_rx_status(&s);
    say("task %s%s, told %s, %s the work area\n", s.task ? "on" : "off", s.no_mem ? " (no heap for it)" : "",
        s.run >= 0 && s.run < (int)(sizeof run / sizeof run[0]) ? run[s.run] : "?", s.held ? "holds" : "does not hold");
    say("%lu answers; the last: code %d, confidence %d, %d Hz, shift %d, on %lu Hz in mode %d\n",
        (unsigned long)s.windows, s.code, s.confidence, s.freq_hz, s.shift_hz, (unsigned long)s.dial_hz, s.mode);
    say("analysis of six seconds: last %lu us, slowest %lu us; %lu samples lost; %lu bytes of stack never used\n",
        (unsigned long)s.last_us, (unsigned long)s.worst_us, (unsigned long)s.lost, (unsigned long)s.stack_free);
    return CMD_OK;
}

/* "coldstart": the DSP's start against a cold one (Fix 2026-12-19: the
 * image flash read 00 00 00 with the radio's rails still off): how long
 * the flash's ID took at the start, and the rails then and now
 * (drivers/flash_wait.h, power.h). Reads only. */
static int cmd_coldstart(int argc, char **argv)
{
    const struct flash_wait_result *f = &flash_wait_last;

    (void)argv;
    if (argc)
        return CMD_USAGE;
    say("rails (PWRS) at this start: %s\n", !power_rails_were_off()
        ? "already on (left on by BOOT.BIN or the run before: a warm start)"
        : flash_wait_rails_raised ? "off at the DSP's start, switched on there"
        : "off, switched on by main (a cold start)");
    if (!f->reads) {
        say("image flash: not read (the DSP not started yet)\n");
    } else {
        say("image flash ID %02x %02x %02x: %s after %lu ms, %lu read%s\n", f->id[0], f->id[1],
            f->id[2], f->error ? dsp_error(f->error) : flash_id_answers(f->id) ? "answered"
            : "no answer", (unsigned long)f->waited_ms, (unsigned long)f->reads,
            f->reads == 1 ? "" : "s");
        if (flash_wait_rails_ms == POWER_RAILS_LONG)
            say("rails at the DSP's start: on long before\n");
        else
            say("rails at the DSP's start: on %lu ms (read once on %d ms at least)\n",
                (unsigned long)flash_wait_rails_ms, FLASH_RAILS_SETTLE_MS);
    }
    say("rails now: P7_15 %s\n", P(7) >> 15 & 1 ? "high" : "low");
    {   /* the sub-CPU's start against the V/UHF LO's init (radio.h) */
        const struct radio_start_times *t = &radio_start_times;
        uint32_t sent = radio_sub_sent_hz();

        say("ms since power-on: sub-CPU started (lcd_on) %lu, V/UHF LO init (radio_init) %lu, "
            "first frequency %lu (%lu Hz)\n", (unsigned long)t->sub_start_ms, (unsigned long)t->lmx_ms,
            (unsigned long)t->freq_ms, (unsigned long)t->freq_hz);
        say("order: %s\n", !t->sub_start_ms || !t->lmx_ms ? "not both yet"
            : t->sub_start_ms <= t->lmx_ms ? "sub-CPU first, then the LO init (as stock)"
            : "LO init first, then the sub-CPU reset");
        if (t->again_n)
            say("LO init asked again after a sub-CPU reset: %u time%s, last at %lu ms\n", t->again_n,
                t->again_n == 1 ? "" : "s", (unsigned long)t->again_ms);
        say("sub-CPU: %u resets, %u LO inits asked, %u whole blocks; frequency last sent %s",
            sublink_stats()->resets, sublink_stats()->radio_inits, sublink_stats()->blocks,
            sent == 0xFFFFFFFFu ? "none\n" : "");
        if (sent != 0xFFFFFFFFu)
            say("%lu Hz\n", (unsigned long)sent);
        say("V/UHF LO: UNLK (P0_4) %s at %lu Hz%s\n", radio_pll_unlk() ? "high" : "low",
            (unsigned long)radio.hz, radio.hz < 25000000 ? " (LO off below 25 MHz)" : "");
    }
    return CMD_OK;
}

/* "region": E or J, what it was told from, and tx_guard's state (radio_region.h).
 * Reads only; nothing private (the serial number is never read). */
static int cmd_region(int argc, char **argv)
{
    char t[400];

    (void)argv;
    if (argc)
        return CMD_USAGE;
    radio_region_report(t, sizeof t);
    for (char *p = t, *e; *p; p = e) {        /* a line at a time: say() takes 160 */
        char c;

        e = strchr(p, '\n');
        e = e ? e + 1 : p + strlen(p);
        c = *e;
        *e = 0;
        say("%s", p);
        *e = c;
    }
    return CMD_OK;
}

/* "filter": the receive filter, its presets, shape and PBT (radio_ui.h) */
static int cmd_filter(int argc, char **argv)
{
    char t[96];

    (void)argv;
    if (argc)
        return CMD_USAGE;
    radio_ui_filter_text(t, sizeof t);
    say("%s\n", t);
    return CMD_OK;
}

/* "rds [clear]": WFM's RDS (modes/rds.c), what the station sends and how
 * the decoder does */
/* PSKReporter (pskrep.h): what it is doing */
static int cmd_pskrep(int argc, char **argv)
{
    if (argc)
        return CMD_USAGE;
    pskrep_info();
    return CMD_OK;
}

/* "who heard my call" (heard_run.h): what it is doing */
static int cmd_heard(int argc, char **argv)
{
    if (argc)
        return CMD_USAGE;
    heard_run_info();
    return CMD_OK;
}

/* the station page's LOOK UP online (lookup_net.h): how it stands, no secret */
static int cmd_lookup(int argc, char **argv)
{
    if (argc)
        return CMD_USAGE;
    lookup_net_report();
    return CMD_OK;
}

/* "100", "100.0", "88.5": tenths of a hertz; -1 not a number like that */
static int tone_dhz(const char *s)
{
    int v = 0, n = 0;

    for (; *s >= '0' && *s <= '9'; s++, n++)
        v = v * 10 + (*s - '0');
    if (!n || n > 3)
        return -1;
    v *= 10;
    if (*s == '.') {
        s++;
        if (*s >= '0' && *s <= '9')
            v += *s++ - '0';
    }
    return *s ? -1 : v;
}

/* tone scan (#120, tone_sql.h): "tone scan" starts listening for the
 * CTCSS tone a station sends (FM, not in DTCS), or says what was found;
 * "tone scan stop" ends it; "tone scan set" makes the tone found the one
 * TONE and TSQL use (saved; the mode is left as it is) and ends it.
 * Receive only: it never transmits or keys. */
static int tone_scan_cmd(const char *arg)
{
    unsigned now = cp_tune_now();
    struct tone_cfg c = radio_tone;
    int f = radio_tone_found, dhz = f >= 0 && f < TONE_CTCSS_N ? tone_ctcss_dhz[f] : 0;

    if (arg && same_text(arg, "stop")) {
        radio_tone_scan = 0;
        say("tone scan: stopped\n");
        return CMD_OK;
    }
    if (arg && same_text(arg, "set")) {
        if (!dhz) {
            say("tone scan: no tone found yet\n");
            return CMD_OK;
        }
        c.ctcss = f;
        if (cp_tune_tone(&c, now)) {
            return not_kept("tone scan");       /* the scan goes on: what it found stays */
        }
        radio_tone_scan = 0;
        say("tone scan: CTCSS %d.%d Hz set (mode %s, as it was)\n", dhz / 10, dhz % 10, tone_mode_name(c.mode));
        return CMD_OK;
    }
    if (arg)
        return CMD_USAGE;
    if (!radio_tone_scan) {
        if (radio.mode != RADIO_FM) {
            say("tone scan: FM only\n");
            return CMD_OK;
        }
        if (!tone_scan_ok(&radio_tone)) {
            say("tone scan: CTCSS only, not in DTCS\n");
            return CMD_OK;
        }
        radio_tone_found = -1;
        radio_tone_scan = 1;
        say("tone scan: listening for a CTCSS tone (receive only)%s; \"tone scan\" again for the result\n",
            dsp_from_sd ? "" : ", but not our DSP program: none will be heard");
        return CMD_OK;
    }
    if (dhz)
        say("tone scan: %d.%d Hz heard; \"tone scan set\" takes it\n", dhz / 10, dhz % 10);
    else
        say("tone scan: listening, no tone yet\n");
    return CMD_OK;
}

/* FM's tone squelch (drivers/tone_sql.h; FUNCTION > TONE and MULTI set it
 * too): its state; the mode, the CTCSS tone, the DCS code and polarity
 * (saved); the 1750 Hz burst for MS (not saved, only on an FM
 * transmission tx_guard allowed); tone scan (above). Changes from the USB
 * console only. It keys nothing. */
static int cmd_tone(int argc, char **argv)
{
    unsigned now = cp_tune_now();       /* before anything is read */
    struct tone_cfg c = radio_tone;
    char tag[16];
    int i;

    if (argc) {
        if (!remote_local()) {
            say("tone: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
            return CMD_OK;
        }
        if (argc == 1 && same_text(argv[0], "off"))
            c.mode = TONE_OFF;
        else if (argc == 1 && same_text(argv[0], "tone"))
            c.mode = TONE_TONE;
        else if (argc == 1 && same_text(argv[0], "tsql"))
            c.mode = TONE_TSQL;
        else if (argc == 1 && same_text(argv[0], "dtcs"))
            c.mode = TONE_DTCS;
        else if (argc == 2 && same_text(argv[0], "ctcss")) {
            int dhz = tone_dhz(argv[1]);

            for (i = 0; i < TONE_CTCSS_N && tone_ctcss_dhz[i] != dhz; i++)
                ;
            if (i == TONE_CTCSS_N) {
                say("tone ctcss: not one of the 50 tones (67.0 .. 254.1)\n");
                return CMD_OK;
            }
            c.ctcss = i;
        } else if ((argc == 2 || argc == 3) && same_text(argv[0], "dcs")) {
            int ok, code = (int)parse_number(argv[1], 8, &ok);

            if (!ok || tone_dcs_index(code) < 0) {
                say("tone dcs: not one of the 104 codes (023 .. 754)\n");
                return CMD_OK;
            }
            if (argc == 3 && !same_text(argv[2], "n") && !same_text(argv[2], "r"))
                return CMD_USAGE;
            c.dcs = code;
            c.dcs_inv = argc == 3 && same_text(argv[2], "r");
        } else if ((argc == 1 || argc == 2) && same_text(argv[0], "scan")) {
            return tone_scan_cmd(argc == 2 ? argv[1] : 0);
        } else if ((argc == 1 || argc == 2) && same_text(argv[0], "burst")) {
            int ok = 1, ms = argc == 2 ? (int)parse_number(argv[1], 10, &ok) : 1000;

            if (!ok || ms < 1 || ms > TONE_BURST_MAX_MS)
                return CMD_USAGE;
            radio_tone_burst = ms;
            say("tone burst: 1750 Hz for %d ms on an FM transmission now going (none starts for it)\n", ms);
            return CMD_OK;
        } else
            return CMD_USAGE;
        if (cp_tune_tone(&c, now)) {
            return not_kept("tone");
        }
    }
    tone_tag(&radio_tone, tag, sizeof tag);
    i = tone_ctcss_dhz[radio_tone.ctcss];
    say("tone %s: CTCSS %d.%d Hz, DCS %d%d%d%c; %s%s\n", tone_mode_name(radio_tone.mode), i / 10, i % 10,
        radio_tone.dcs >> 6 & 7, radio_tone.dcs >> 3 & 7, radio_tone.dcs & 7, radio_tone.dcs_inv ? 'R' : 'N',
        tag[0] ? "tag " : "", tag);
    say("tone: word %x, reading %x, audio %s by the tone%s\n", (unsigned)tone_word(&radio_tone, 0),
        (unsigned)radio_tone_reading, radio_tone_open ? "open" : "shut", dsp_from_sd ? "" : " (not our DSP: none)");
    return CMD_OK;
}

/* instant replay (replay.h): play, stop, save as the SPEECH key does; its state */
static int cmd_replay(int argc, char **argv)
{
    struct replay_status s;

    if (argc > 1)
        return CMD_USAGE;
    if (argc == 1) {
        if (same_text(argv[0], "play"))
            replay_play();
        else if (same_text(argv[0], "stop"))
            replay_stop();
        else if (same_text(argv[0], "save"))
            replay_save();
        else
            return CMD_USAGE;
    }
    replay_status(&s);
    if (s.seconds)
        say("ON, %d s kept: %lu bytes of the heap; %lu ms heard\n", s.seconds, (unsigned long)s.bytes,
            (unsigned long)s.heard_ms);
    else if (s.refused)
        say("refused: no room for %d s\n", s.refused);
    else
        say("OFF\n");
    if (s.state == REPLAY_PLAYING)
        say("playing: %lu of %lu ms\n", (unsigned long)s.play_ms, (unsigned long)s.play_total_ms);
    if (s.saving)
        say("saving\n");
    say("%s\n", s.note[0] ? s.note : "-");
    return CMD_OK;
}

static int cmd_rds(int argc, char **argv)
{
    static const char *const how[4] = { "clean", "mended", "known", "told" };

    if (argc == 1 && same_text(argv[0], "clear")) {
        rds_clear();
        say("cleared\n");
        return CMD_OK;
    }
    if (argc == 1 && same_text(argv[0], "pairs")) {     /* the name's, oldest first: when, place, letters, blocks B and D */
        uint32_t n = rds.pair_count, now = rds.bits;

        for (uint32_t k = n > RDS_PAIRS ? n - RDS_PAIRS : 0; k != n; k++) {
            struct rds_pair p = rds.pairs[k % RDS_PAIRS];
            unsigned long ago = (unsigned long)(now - p.at) * 10 / 1187;

            say("-%lu.%lu s  %d \"%c%c\"  B %s, D %s\n", ago / 10, ago % 10, p.seg,
                p.two >> 8 >= 0x20 && p.two >> 8 < 0x7F ? p.two >> 8 : '?',
                (p.two & 0xFF) >= 0x20 && (p.two & 0xFF) < 0x7F ? p.two & 0xFF : '?', how[p.b & 3], how[p.d & 3]);
        }
        say("%lu pairs; PS \"%s\"\n", (unsigned long)n, rds.ps);
        return CMD_OK;
    }
    if (argc)
        return CMD_USAGE;
    if (rds.pi >= 0)
        say("PI %04X  PTY %d  TP %d TA %d %s\n", rds.pi, rds.pty, rds.tp, rds.ta, rds.ms ? "music" : "speech");
    else
        say("no PI yet\n");
    say("PS \"%s\"%s\n", rds.ps, rds.ps_have == 15 ? "" : " (not all of it yet)");
    say("RT \"%s\"\n", rds.rt);
    if (rds.ct_valid)
        say("CT %04d-%02d-%02d %02d:%02d local\n", rds.ct_year, rds.ct_mon, rds.ct_day, rds.ct_hour, rds.ct_min);
    {
        int f10 = (int)(rds.freq_hz * 10.0f), c10 = (int)(rds.chip_hz * 10.0f);

        say("%s; %lu samples, %lu bits, blocks %lu good %lu mended %lu bad, %lu groups, %lu syncs; level %d\n",
            rds.synced ? "synced" : "searching", (unsigned long)rds.samples, (unsigned long)rds.bits,
            (unsigned long)rds.blocks_ok, (unsigned long)rds.blocks_fixed, (unsigned long)rds.blocks_bad,
            (unsigned long)rds.groups,
            (unsigned long)rds.syncs, (int)rds.level);
        say("carrier %s%d.%d Hz, chip clock %d.%d Hz, pairing same-sign %d%% / %d%%, %lu flips\n",
            f10 < 0 ? "-" : "+", (f10 < 0 ? -f10 : f10) / 10, (f10 < 0 ? -f10 : f10) % 10,
            c10 / 10, c10 % 10, (int)(rds.same0 * 100), (int)(rds.same1 * 100),
            (unsigned long)rds.align_flips);
        say("after the loop: I %d%%, Q %d%% of the power\n",
            (int)(100 * rds.pi_pow / (rds.pi_pow + rds.pq_pow + 1e-9f)),
            (int)(100 * rds.pq_pow / (rds.pi_pow + rds.pq_pow + 1e-9f)));
    }
    say("groups:");
    for (int i = 0; i < 32; i++)
        if (rds.group_count[i])
            say(" %d%c %lu", i / 2, i & 1 ? 'B' : 'A', (unsigned long)rds.group_count[i]);
    say("\n");
    return CMD_OK;
}

/* a scan, and its list once there: some seconds, the watchdog fed (this
 * is the remote task) */
static void scan_wait(void)
{
    if (!wifi_scan_possible()) {
        say("the module is not running: wifi on first\n");
        return;
    }
    wifi_scan();
    say("scanning...\n");
    for (int i = 0; i < 100 && wifi_scanning(); i++) {     /* at most 10 s */
        watchdog_feed();
        vTaskDelay(pdMS_TO_TICKS(100));
    }
}

/* "wifi": the Wi-Fi's state; on, off, a scan, a network to join; the
 * network command line on or off, its password (none given: none);
 * 802.11 power save on or off; TCI on or off */
static int cmd_wifi(int argc, char **argv)
{
    if (argc == 1 && same_text(argv[0], "on"))
        wifi_set_on(1);
    else if (argc == 1 && same_text(argv[0], "off"))
        wifi_set_on(0);
    else if (argc == 1 && same_text(argv[0], "scan"))
        scan_wait();
    else if (argc == 2 && same_text(argv[0], "join") && wifi_join_saved(argv[1]))
        ;                               /* a saved one: its password as it is */
    else if ((argc == 2 || argc == 3) && same_text(argv[0], "join")) {
        if (wifi_set_network(argv[1], argc == 3 ? argv[2] : ""))
            fail("not saved: %d networks at most, no control characters", WIFI_NETS_MAX);
    }
    else if (argc == 2 && same_text(argv[0], "console") &&
             (same_text(argv[1], "on") || same_text(argv[1], "off")))
        wifi_set_console(same_text(argv[1], "on"), 0);
    else if ((argc == 2 || argc == 3) && same_text(argv[0], "console") &&
             same_text(argv[1], "pass"))
        wifi_set_console(1, argc == 3 ? argv[2] : "");
    else if (argc == 2 && same_text(argv[0], "tci") &&
             (same_text(argv[1], "on") || same_text(argv[1], "off")))
        wifi_set_tci(same_text(argv[1], "on"));
    else if (argc == 2 && same_text(argv[0], "powersave") &&
             (same_text(argv[1], "on") || same_text(argv[1], "off")))
        wifi_set_power_save(same_text(argv[1], "on"));
    else if (argc)
        return CMD_USAGE;
    wifi_say_status();
    return CMD_OK;
}

/* "voc fdv" only where FreeDV is linked (src/Makefile FREEDV=1); else it is
 * FREEDV.BIN's (docs/FREEDV.md) */
#ifdef SBX_FREEDV
#define VOC_FDV_USAGE "|fdv [700D|700E|1600]"
#define VOC_FDV_HELP "; FreeDV's mode"
#else
#define VOC_FDV_USAGE ""
#define VOC_FDV_HELP ""
#endif
static int cmd_xvert(int argc, char **argv)
{
    static const char *const st[] = { "none", "one was on before the start", "on" };
    const struct xvert *x;

    if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        if (!remote_local()) {
            say("xvert: the USB console only (not Wi-Fi or Bluetooth)\n");
            return 0;
        }
        xvert_run_unlock(same_text(argv[0], "unlock"));
    } else if (argc) {
        return CMD_USAGE;
    }
    x = xvert_run_now();
    say("xvert: %s%s%s; transmit through one %s; tx_guard %s\n", st[xvert_run_state()], x ? ": " : "", x ? x->name : "",
        xvert_run_tx_locked() ? "locked (not bench-checked)" : "unlocked",
        tx_guard_xvert_how() == TXG_XV_NONE ? "as without" : tx_guard_xvert_how() == TXG_XV_ON ? "limits" : "holds");
    return 0;
}

static int cmd_mod(int argc, char **argv)
{
    if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        if (!remote_local()) {
            say("mod: the USB console only (not Wi-Fi or Bluetooth)\n");
            return 0;
        }
        mod_in_unlock(same_text(argv[0], "unlock"));
    } else if (argc) {
        return CMD_USAGE;
    }
    say("mod: MOD Input %s (SET > Function); USB %s; the PTT sends the %s now\n", mod_in_usb() ? "USB" : "MIC",
        mod_in_locked() ? "locked (not bench-checked)" : "unlocked",
        mod_in_ptt_src(radio.mode) == RADIO_TX_AUDIO_USB ? "PC's sound" : "microphone");
    return 0;
}

static int cmd_isb(int argc, char **argv)
{
    int bad = 0;

    if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        if (!remote_local()) {
            say("isb: the USB console only (not Wi-Fi or Bluetooth)\n");
            return 0;
        }
        bad = ssb_rx_isb_unlock(same_text(argv[0], "unlock"));
    } else if (argc == 1 && (same_text(argv[0], "pc") || same_text(argv[0], "off"))) {
        bad = ssb_rx_set_other(same_text(argv[0], "pc"));
    } else if (argc) {
        return CMD_USAGE;
    }
    if (bad)
        say("isb: not while transmitting\n");
    say("isb: %s; transmit %s; the other sideband %s\n", ssb_rx_how() == SSBRX_ISB ? "chosen" : "not chosen (QUICK > SSB RX)",
        ssb_rx_isb_locked() ? "locked (not bench-checked)" : "unlocked", ssb_rx_other() ? "the PC's sound" : "silent");
    return 0;
}

static int cmd_dprs(int argc, char **argv)
{
    struct settings s;

    if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        if (!remote_local()) {
            say("dprs: the USB console only (not Wi-Fi or Bluetooth)\n");
            return 0;
        }
        dprs_tx_unlock(same_text(argv[0], "unlock"));
    } else if (argc) {
        return CMD_USAGE;
    }
    settings_get(&s);
    say("dprs: Send Position %s, %s\n", s.dprs_tx == DPRS_SAVED_ON ? "ON" : "OFF",
        dprs_tx_locked() ? "locked (not bench-checked)" : "unlocked");
    return 0;
}

const struct remote_command ui_commands[] = {
    { "ui", "main|debug|demo|nodemo|history|dvdash|reload [NAME]|default|warn|page|open [NAME]|touch X Y [MS]|key NAME|dial NAME N", 1,
      "the screen; made-up scope data; the layout file; the MENU page open; a page opened by its name (no NAME: the names); inputs as if from the panel", cmd_ui },
    { "band", "[NAME|FREQ]", 0, "the frequency; a band key (20M, 2M, GENE: where it was left) or a frequency (14074000, 14.074) tuned, the mode kept; refused while transmitting; never Transmit or the power (band_cmd.c)", cmd_band },
    { "scan", "[rate [S]|time BUSY EMPTY [N]]", 0, "how fast SCAN and SCANNER go: channels a second; the time from a retune to readings that say what the channel is, between two frequencies in FM or AM; receive only (scan_cmd.c)", cmd_scan },
    { "app", "[NAME [FREQ [MODE]] [KEY=VALUE ...]]", 0, "the card apps, or one started with what it is told (app_cmd.c); never Transmit or a power", cmd_app },
    { "call", "[show OFF|LINE|CARD]", 0, "the digital voice call now, or the last (drivers/call_rx.c); how it shows", cmd_call },
    { "dup", "[simplex|-|+|offset 10m|6m|2m|70cm KHZ|auto on|off|default|rev]", 0,
      "FM/DV repeater duplex: the direction, offsets, Auto Repeater, where a key-up would transmit; set from USB only (drivers/duplex.h)", cmd_dup },
    { "refcal", "[start|stop|meas]", 0, "the reference's calibration; meas: a carrier near here, measured (refcal.c)", cmd_refcal },
    { "coldstart", "", 0, "the DSP's start: the radio's rails (PWRS) and how long the image flash's ID took (drivers/flash_wait.h)", cmd_coldstart },
    { "region", "", 0, "E (export) or J (Japan) radio: the sub-CPU's version, the EEPROM tag, the destination code, the transmit lock (radio_region.c)", cmd_region },
    { "key", "[S]", 0, "the KEY jack's dot and dash ladders (AN4, AN5) for S seconds", cmd_key },
    { "keyer", "[type elec|bug|straight|mode a|b|rev|bkin on|off|wpm|pitch|ratio|rise|side|delay N]", 0, "the CW keyer's settings, not saved (radio.c radio_key)", cmd_keyer },
    { "smeter", "[S]", 0, "the S-meter: the DSP's field, stock's S value, dB over S9, mode, passband, FPGA (radio.c); S: least, average, most over S seconds", cmd_smeter },
    { "autoid", "", 0, "the mode detector behind the scope's mode labels: its state, last answer, time and stack (autoid_rx.c)", cmd_autoid },
    { "filter", "", 0, "the receive filter: FIL1..3's widths (* a FILTER popup preset), the shape, PBT, what the settings keep (radio_ui.c)", cmd_filter },
    { "rds", "[clear | pairs]", 0, "WFM's RDS: the station's PI, PTY, PS name, radio text, time; the decoder's state (modes/rds.c)", cmd_rds },
    { "wifi", "[on|off|scan|join SSID [PW]|console on|off|pass [PW]|powersave on|off|tci on|off]", 0, "Wi-Fi: its state; on or off, a scan, a network to join; the command line on TCP port 7050, its password; 802.11 power save; receive-only TCI on port 40001 (wifi/wifi.c)", cmd_wifi },
    { "ids", "[ID|make|stop]", 0, "the ID database, " IDS_FILE " and " CODEPLUG_FILE ", or an ID in IDS.BIN; make it from " IDS_CSV " (ids.c, ids_make.c, cp_card.c)", cmd_ids },
    { "stn", "[CALL|ID|page]", 0, "one station from every source, each part with where it came from (stn_card.c); page: the station page on show", cmd_stn },
    { "qso", "[offer [CALL]|close|page]", 0, "the one-touch entry card (qso_entry.c): open it filled from the radio (offer), close it, or read it (page); saves a contact, keys nothing", cmd_qso },
    { "ft8", "[call CALL|grid GRID|unlock|lock|offset HZ]", 0,
      "FT8 transmit: our call and grid, the TX offset; unlock (not saved, NOT bench-tested) (ft8_tx.c)", ft8_cmd },
    { "aprs", "[set ssid N|path N|symbol N|comment TEXT | map on|off]", 0,
      "the APRS beacon's SSID, path, symbol and comment (USB only, saved), and whether its page opens on the map (saved); sends nothing", cmd_aprs },
    { "bbs", "[set conns|conn|idle|keyed|rest|frame|window VALUE]", 0,
      "the packet BBS's AUTO limits, each with its range; set one (USB only; kept on the card, BBS\\BBS.CFG) (pkt_link.c, pkt_cfg.h)", pkt_link_cmd },
    { "gen_tx", "[unlock|lock ft8|wspr|psk|freedv|...]", 0,
      "the shared transmit path: each mode locked, armed, transmitting; unlock for the bench (USB only, not saved, NOT bench-tested) (gen_tx.c)", gen_tx_cmd },
    { "dvtx", "[unlock|lock dmr|ysf|p25|nxdn|m17|mem|reply]", 0,
      "the DV modes' TX settings: what a PTT sends now (the fixed values while locked); unlock for the bench (USB only, not saved, NOT bench-tested) (dv_tx_cmd.c)", dv_tx_cmd },
    { "dmrrpt", "[unlock|lock|delay N]", 0,
      "DMR through a repeater: its state; unlock it for the bench (USB only, not saved, NOT bench-tested); the delay, samples at 24 kHz (firmware/docs/DMR_REPEATER.md)", dmr_rpt_cmd },
    { "pskrep", "", 0, "PSKReporter (SET > Function): on or off, our call and 4-character grid, the socket, the next report, the spots (pskrep_run.c)", cmd_pskrep },
    { "heard", "", 0, "who heard my call (SET > Function > Heard Map): on or off, ready, the stations on the map, the next query, how the last one ended (heard_run.c)", cmd_heard },
    { "lookup", "", 0, "the station page's LOOK UP online (SET > Function > Call Lookup): on or off, which logins the card has, how the last one ended; no name, no password (lookup_net.c)", cmd_lookup },
    { "tone", "[off|tone|tsql|dtcs|ctcss HZ|dcs NNN [n|r]|burst [MS]|scan [stop|set]]", 0,
      "FM's tone squelch: its state; the mode, CTCSS tone, DCS code (saved); the 1750 Hz burst on a transmission going; tone scan: the CTCSS tone heard, set it (USB only; keys nothing) (drivers/tone_sql.h)", cmd_tone },
    { "replay", "[play|stop|save]", 0, "instant replay (SET > Function, the SPEECH key): play, stop or save the last seconds heard; its state (replay.c)", cmd_replay },
    { "hotspot", "[unlock|lock|p25send on|off]", 0, "the hotspot (MENU > DV > DV GW): the link, the calls, RF -> net and net -> RF, its stack and the heap; unlock|lock its RF TX bench lock; p25send on|off a handheld's P25 calls to a P25 reflector, not proven (both USB console, never saved) (hotspot.c)", cmd_hotspot },
    { "allstar", "[connect NODE|end]", 0,
      "AllStar (MENU > DV > NET VOICE): link this node to another over Wi-Fi, the PTT talks to it, never on the air; its state (as_run.c)", cmd_allstar },
    { "echolink", "[find TEXT|connect CALL|end]", 0,
      "EchoLink (MENU > DV > NET VOICE): find or call a station over Wi-Fi, the PTT talks to it, never on the air; its state (el_run.c)", cmd_echolink },
    { "xvert", "[unlock|lock]", 0,
      "the transverter in use (SET > Function > Transverter); unlock transmitting through one for the bench check (USB only, not saved)", cmd_xvert },
    { "mod", "[unlock|lock]", 0,
      "MOD Input (SET > Function): whose sound the PTT sends; unlock USB, the PC's, for the bench check (USB only, not saved)", cmd_mod },
    { "isb", "[unlock|lock|pc|off]", 0,
      "ISB transmit: its state; unlock it for the bench (USB only, not saved, NOT bench-tested); the PC's sound on the other sideband, or nothing", cmd_isb },
    { "dprs", "[unlock|lock]", 0,
      "D-PRS, our position in D-STAR's slow data (SET > DV My Station > Send Position): its state; unlock it for the bench check (USB only, not saved)", cmd_dprs },
    { "netterm", "[on|off|unlock|lock]", 0,
      "Network Terminal (MENU > DV > DV GW > TERM): the mic to the network over Wi-Fi, never on the air; unlock its TX (USB only, not saved, NOT tried on a radio) (nt.c)", cmd_netterm },
#ifdef SBX_UPDATE                       /* make UPDATE=1 (src/Makefile) */
    { "update", "[status|check|get|install|rollback|recover] [older] [channel]", 0,
      "the online update, from a release copied to the card's update folder IN (no Wi-Fi yet): check, download and check, install, go back, mend a cut one (update_cmd.c; PC-tested only)", cmd_update },
#endif
    { "voc", "bench [N]|xbench [N]|rx [clear]|frames [FIRST [N]]|play on|off|test|link [clear]" VOC_FDV_USAGE, 1, "the vocoders on the ARM (all of them): bench, the hotspot's transcoder per pair (xbench, XBENCH=1 builds), the frames received, the sound to the DSP, self-tests; the modes on the ARM (link)" VOC_FDV_HELP " (voc_cmd.c)", cmd_voc },
};
const int ui_n_commands = sizeof ui_commands / sizeof ui_commands[0];

void ui_cmd_started(int rebuild)
{
    int r = ask_file(LAYOUT_FILE);

    if (r && r != E_NOFILE)
        LOGW("layout: %s: %s", LAYOUT_FILE, error_name(r));
    if (r && rebuild && ui_layout_state != UI_LAYOUT_WANTED) {  /* the built-in layout, built again */
        ui_layout_text = 0;
        __asm__ volatile("" ::: "memory");
        ui_layout_state = UI_LAYOUT_WANTED;
    }
}
