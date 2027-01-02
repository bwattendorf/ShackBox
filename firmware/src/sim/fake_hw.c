/* The screen simulator's hardware (docs/SIMULATOR.md): what the screen
 * reads of the GPS, Bluetooth, the charger, USB, Wi-Fi, the backlight and
 * the console, as a radio on the bench would have it: the GPS with a fix
 * and the time (sim_set_utc, sim_set_position), Bluetooth on, Wi-Fi off,
 * USB plugged in, 7.8 V. Nothing here talks to anything. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include "FreeRTOS.h"
#include "adc.h"
#include "bt.h"
#include "charger.h"
#include "gps.h"
#include "host.h"
#include "i2c.h"
#include "lcd.h"
#include "log.h"
#include "remote.h"
#include "rtc_rx8803.h"
#include "sd.h"
#include "sim.h"
#include "sublink.h"
#include "tcp_client.h"
#include "settings.h"
#include "tcp_stream.h"
#include "wifi_roots.h"
#include "timeset.h"
#include "udp_peer.h"
#include "usb.h"
#include "watchdog.h"
#include "web.h"
#include "wifi.h"
#include "wifi_nets.h"

int sim_verbose;

const char app_name[] = "ShackBox screen simulator (FreeRTOS V11.1.0 stand-in, LVGL 9.2.2)";

/* ---------------------------------------------- the console and the log */

static void out(const char *pre, const char *fmt, va_list ap)
{
    char s[256];

    vformat(s, sizeof s, fmt, ap);
    if (sim_verbose)
        fprintf(stderr, "%s%s", pre, s);
}

void say(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    out("", fmt, ap);
    va_end(ap);
}

void fail(const char *fmt, ...)
{
    va_list ap;

    va_start(ap, fmt);
    out("error: ", fmt, ap);
    va_end(ap);
    if (sim_verbose)
        fprintf(stderr, "\n");
}

/* the simulator keeps no log file; Winlink's key and password are never
 * given to log_write anyway (wl_run.c, wlgw_run.c) */
void log_secret(int slot, const char *text)
{
    (void)slot;
    (void)text;
}

/* the log's lines are printed here (log_write), not kept: an empty log to
 * read back (the bug report's LOG section, lib/log.h) */
int log_read_line(uint32_t *from, char *out, int max)
{
    (void)from;
    if (out && max > 0)
        out[0] = 0;
    return 0;
}

uint32_t log_head(void)
{
    return 0;
}

uint32_t log_oldest(void)
{
    return 0;
}

void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{
    va_list ap;

    if (!sim_verbose)
        return;
    fprintf(stderr, "%7u.%03u %c %-6s ", (unsigned)(sim_ms / 1000), (unsigned)(sim_ms % 1000),
            "EWID"[level & 3], tag);
    va_start(ap, fmt);
    out("", fmt, ap);
    va_end(ap);
    fprintf(stderr, "\n");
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

int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}

int remote_busy(void)
{
    return 0;
}

void watchdog_feed(void)
{
}

void rtos_recover(const char *why)
{
    fprintf(stderr, "sim: stopped: %s\n", why);
    exit(3);
}

/* ------------------------------------------------------------- the card */

/* sd_read and sd_write: the card image (host.c, host_card; sim_main.c) */
static int card_in;

void sim_card_present(int in)
{
    card_in = in;
}

int sd_card_present(void)
{
    return card_in;
}

int sd_init(void)
{
    return card_in ? 0 : -2;            /* E_NOCARD */
}

int sd_is_sdhc(void)
{
    return 1;
}

/* ------------------------------------------------------------- the GPS */

struct gps_state gps;
static int64_t utc0 = 1797432415;       /* 2026-12-16 14:46:55 UTC at sim_ms 0 */
static int gps_on = 1;

void sim_set_utc(int64_t unix_s)
{
    utc0 = unix_s - sim_ms / 1000;
}

void sim_set_position(int32_t lat_e6, int32_t lon_e6)
{
    gps.lat_e6 = lat_e6;
    gps.lon_e6 = lon_e6;
}

/* the clock chip (drivers/rtc_rx8803.c, the real one, reads it here): it
 * keeps the made-up UTC + @off seconds (a zone); @state 0 well, 1 it lost
 * its time (VLF), 2 it does not answer. Not to be written */
static int chip_state;
static int32_t chip_off;
struct i2c_bus i2c_riic1;

void sim_clock_chip(int state, int32_t off)
{
    chip_state = state;
    chip_off = off;
}

int i2c_read(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw, uint8_t *buf, int n)
{
    struct timeset_tm c;
    struct rtc_time t = { 0 };
    uint8_t r[RTC_REGS] = { 0 };

    if (dev != 0x32 || chip_state == 2 || nw != 1 || wr[0] || n > (int)sizeof r)
        return -1;
    timeset_civil((uint32_t)(utc0 + sim_ms / 1000 + chip_off), &c);
    t.year = c.year, t.month = c.month, t.day = c.day;
    t.hh = c.hh, t.mm = c.mm, t.ss = c.ss;
    rtc_encode(&t, r);
    r[14] = chip_state == 1 ? 3 : 0;
    r[15] = 0x40;
    for (int i = 0; i < n; i++)
        buf[i] = r[i];
    return 0;
}

int i2c_write(struct i2c_bus *bus, uint8_t dev, const uint8_t *wr, int nw)
{
    return -1;
}

/* days since 1970-01-01 as a date (H. Hinnant's civil_from_days) */
static void civil(int64_t z, int *y, int *m, int *d)
{
    int64_t era, doe, yoe, doy, mp;

    z += 719468;
    era = (z >= 0 ? z : z - 146096) / 146097;
    doe = z - era * 146097;
    yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    mp = (5 * doy + 2) / 153;
    *d = (int)(doy - (153 * mp + 2) / 5 + 1);
    *m = (int)(mp < 10 ? mp + 3 : mp - 9);
    *y = (int)(yoe + era * 400 + (*m <= 2));
}

/* every 100 ms: a new second, as the receiver's RMC sentence brings it */
static void sub_poll(void);

void sim_hw_poll(void)
{
    static int64_t shown = -1;
    int64_t t = utc0 + sim_ms / 1000, s = t % 86400;
    int y, m, d;

    sub_poll();                         /* the sub-CPU, once */

    if (!gps_on) {
        gps.on = gps.fix = gps.time_ok = 0;
        return;
    }
    if (t == shown)
        return;
    shown = t;
    civil(t / 86400, &y, &m, &d);
    gps.on = gps.answering = 1;
    lib_strcpy(gps.version, "SIM");
    gps.fix = gps.time_ok = 1;
    gps.quality = 1;
    gps.sats = gps.n_sat = 9;
    gps.fix_type = 3;
    gps_place_step(&gps, sim_ms);
    gps.hdop_x10 = 9;
    gps.alt_dm = 250;
    gps.hh = (int)(s / 3600), gps.mm = (int)(s / 60 % 60), gps.ss = (int)(s % 60);
    gps.year = y, gps.month = m, gps.day = d;
    gps.rmc_ms = sim_ms / 1000 * 1000;
    gps.cycle++;
    gps.best_snr = gps.best_snr_now = 44;
    for (int i = 0; i < gps.n_sat; i++) {
        static const uint8_t sys[9] = { 0, 0, 0, 0, 1, 1, 2, 2, 3 };

        gps.sat[i] = (struct gps_sat){ (uint16_t)(sys[i] == 1 ? 65 + i : 3 + i * 4),
                                       (uint16_t)(i * 40), sys[i], (uint8_t)(15 + i * 8 % 70),
                                       (int8_t)(30 + i * 3 % 15), 1 };
    }
    gps.in_view[0] = gps.heard[0] = 4;
    gps.in_view[1] = gps.heard[1] = 2;
    gps.in_view[2] = gps.heard[2] = 2;
    gps.in_view[3] = gps.heard[3] = 1;
}

void gps_set_on(int on)
{
    gps_on = !!on;
    sim_hw_poll();
}

int gps_wanted(void)
{
    return gps_on;
}

int gps_request(const char *cmd)
{
    (void)cmd;
    return 0;
}

int gps_utc_minutes(void)
{
    return gps.on && gps.time_ok ? gps.hh * 60 + gps.mm : -1;
}

void gps_grid(char *out)
{
    int64_t lon = (int64_t)gps.lon_e6 + 180000000, lat = (int64_t)gps.lat_e6 + 90000000;

    if (!gps.fix) {
        out[0] = 0;
        return;
    }
    out[0] = (char)('A' + lon / 20000000);
    out[1] = (char)('A' + lat / 10000000);
    out[2] = (char)('0' + lon % 20000000 / 2000000);
    out[3] = (char)('0' + lat % 10000000 / 1000000);
    out[4] = (char)('a' + lon % 2000000 * 24 / 2000000);
    out[5] = (char)('a' + lat % 1000000 * 24 / 1000000);
    out[6] = 0;
}

/* ------------------------------------------------------- Bluetooth */

struct bt_state bt = { .on = 1, .booted = 1 };
uint8_t bt_prefer[6];

void bt_start(void)
{
    bt.on = bt.booted = 1;
}

void bt_stop(void)
{
    bt.on = bt.booted = bt.connected = 0;
}

/* A made-up module's search and pairing (no real device here): a search
 * finds a keyboard and a headset at once; pairing the keyboard asks to
 * type a passkey, any other pairs at once. */
static struct bt_found_list sim_found;

int bt_scan(int secs, int modes)
{
    static const uint8_t d[2][9 + 13] = {
        { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x00, 0x05, 0x40, 'T', 'e', 's', 't', ' ', 'K', 'e', 'y', 'b', 'o', 'a', 'r', 'd' },
        { 0x0A, 0x0B, 0x0C, 0x0D, 0x0E, 0x0F, 0x24, 0x04, 0x04, 'T', 'e', 's', 't', ' ', 'H', 'e', 'a', 'd', 's', 'e', 't', 0 },
    };
    struct bt_found f;

    (void)secs;
    if (!bt.on || bt.scanning || bt.pairing)
        return -1;
    memset(&sim_found, 0, sizeof sim_found);
    for (int i = 0; i < 2; i++)
        if (bt_found_parse(d[i], sizeof d[i], modes & 1 ? 0 : 1, &f))
            bt_found_add(&sim_found, &f);
    bt.scans++;
    bt.scan_end = 0;
    return 0;
}

void bt_scan_stop(void)
{
}

int bt_found_get(int i, struct bt_found *f)
{
    if (i < 0 || i >= sim_found.n)
        return 0;
    *f = sim_found.dev[i];
    return 1;
}

int bt_found_count(int *dropped)
{
    if (dropped)
        *dropped = sim_found.dropped;
    return sim_found.n;
}

void bt_found_forget(void)
{
    memset(&sim_found, 0, sizeof sim_found);
}

int bt_pair(int i)
{
    static const uint8_t q[] = { 0x00, 0x11, 0x22, 0x33, 0x44, 0x55, 0x01, '1', '2', '3', '4', '5', '6' };

    if (!bt.on || bt.pairing || i < 0 || i >= sim_found.n)
        return -1;
    bt.pairing = 1;
    if (bt_kind_of(sim_found.dev[i].cls) == BT_KIND_KEYBOARD) {
        bt.asking = bt_ask_parse(q, sizeof q, &bt.ask);
    } else {
        bt.pairing = 0;
        bt.pair_end = 0;
        bt.pairs++;
    }
    return 0;
}

void bt_pair_answer(int yes, const char *pin)
{
    (void)pin;
    bt.asking = 0;
    bt.pairing = 0;
    bt.pair_end = yes ? 0 : 1;
    bt.pairs++;
}

/* the console's research connect: the made-up module never answers */
int bt_connect_to(const uint8_t addr[6], int p, int autob)
{
    (void)addr, (void)p, (void)autob;
    return -1;
}

int bt_disconnect_from(const uint8_t addr[6], int kind)
{
    (void)addr, (void)kind;
    return -1;
}

void bt_pair_stop(void)
{
    if (!bt.pairing)
        return;
    bt.asking = 0;
    bt.pairing = 0;
    bt.pair_end = BT_PAIR_STOPPED;
    bt.pairs++;
}

/* --------------------------------------------- the charger, the LCD, USB */

struct charger_state charger = { .ok = 1, .enabled = 1, .source = 1, .type = 1, .input_ma = 500,
                                 .vbat_mv = 7800, .vsys_mv = 7800, .vbus_mv = 5000 };

void charger_poll(void)
{
    charger.polls++;
}

/* upstream's battery display (9bd89ef): charger.c's own rules on the
 * fake readings above (a battery at 7.8 V, USB) */
int charger_power(void)
{
    if (!charger.ok || !charger.source)
        return CHARGER_ON_BATTERY;
    return charger.vbus_mv > CHARGER_DC_MV ? CHARGER_ON_DC : CHARGER_ON_USB;
}

int charger_no_battery(void)
{
    return charger.ok && charger.source && charger.polls > 1 && charger.vbat_mv < 5500;
}

int charger_percent(void)
{
    int mv = charger.vbat_mv / 2;

    if (!charger.ok || charger.polls < 2 || charger_no_battery())
        return -1;
    return mv >= 4200 ? 100 : mv <= 3300 ? 0 : (mv - 3300) / 9;      /* near enough for the screens */
}

int charger_percent_shown(void)
{
    return charger_percent();
}

static unsigned backlight = 300;

void lcd_backlight(unsigned level)
{
    backlight = level;
}

unsigned lcd_backlight_level(void)
{
    return backlight;
}

unsigned lcd_light(void)
{
    return 500;
}

void lcd_auto_backlight(int first)
{
    (void)first;
    backlight = 300;
}

unsigned adc_read(int ch)
{
    (void)ch;
    return 1023;                        /* the microphone's keys: none pressed */
}

/* The sub-CPU: its whole block once, 1 s after the start, with its
 * version "120x00101x00" carrying the region letter (app/radio_region.h);
 * the destination code made up (00 00 00). The script's "sub E|J|none"
 * (before then) picks the letter, none: it never reports. The EEPROM's
 * tag says the same letter; the rest of the EEPROM is blank (0xFF). */
static int sub_letter = 'E';
static uint8_t sub_regs[SUBLINK_REGS];
static struct sublink_stats sub_stats;
static uint8_t eeprom[0x40000];

void sim_sub_region(int letter)
{
    sub_letter = letter;
}

/* every 100 ms (sim_hw_poll) */
static void sub_poll(void)
{
    char v[13];

    if (sub_stats.blocks || !sub_letter || sim_ms < 1000)
        return;
    format(v, sizeof v, "120%c00101%c00", sub_letter, sub_letter);
    memcpy(sub_regs + 3, v, 12);
    memset(eeprom, 0xFF, sizeof eeprom);
    format((char *)eeprom + 0x3FCC0, 17, "SX4075 V4.51-%c00", sub_letter);
    memset(eeprom + 0x3FC81, 0, 4);
    host_eeprom(eeprom);
    sub_stats.blocks = 1;
    sub_stats.received = 1;
}

const uint8_t *sublink_regs(void)
{
    return sub_regs;
}

const struct sublink_stats *sublink_stats(void)
{
    return &sub_stats;
}

enum usb_state usb_state(void)
{
    return USB_OPEN;
}

const char *usb_state_name(enum usb_state s)
{
    static const char *const names[] = { "no cable", "hub", "attached", "configured", "open" };

    return s <= USB_OPEN ? names[s] : "?";
}

const struct usb_stats *usb_stats(void)
{
    static struct usb_stats s;

    return &s;
}

/* the CI-V port (app/civ_usb.c): no PC on it here */
void usb_init(void)
{
}

void usb_stop(void)
{
}

void usb_civ_enable(int on)
{
    (void)on;
}

int usb_civ_read(uint8_t *buf, int max)
{
    (void)buf;
    (void)max;
    return 0;
}

int usb_civ_write(const void *buf, int n)
{
    (void)buf;
    return n;
}

int usb_civ_ready(void)
{
    return 0;                           /* no PC: CAT PTT never keys here */
}

/* USB audio (app/usb_audio.c): no PC to stream to here */
void usb_audio_enable(int on, int (*pull)(uint8_t *pkt, int max))
{
    (void)on;
    (void)pull;
}

int usb_audio_on(void)
{
    return 0;
}

int usb_audio_streaming(void)
{
    return 0;
}

/* ------------------------------------------------------------- Wi-Fi */

static struct wifi_status wifi = { .state = WIFI_OFF, .scan_n = -1, .name = WIFI_NAME };

void wifi_status(struct wifi_status *s)
{
    *s = wifi;
}

uint32_t wifi_address(int *on)
{
    if (on)
        *on = wifi.on;
    return 0;
}

static int wifi_nap_on;

void wifi_nap(int on)
{
    wifi_nap_on = !!on;
}

int wifi_clients(void)
{
    return 0;
}

void wifi_set_on(int on)
{
    wifi.on = !!on;
    wifi.state = !on ? WIFI_OFF : getenv("SIM_ANSWER") ? WIFI_CONNECTED : WIFI_NO_SSID;
    lib_strcpy(wifi.msg, on ? "simulator: no network" : "");
    wifi.changes++;
}

static struct wifi_nets wnets = { 2, { { "SHACK", "made-up-pass" }, { "guest", "" } } };

int wifi_set_network(const char *ssid, const char *pass)
{
    if (wnets_put(&wnets, ssid, pass) < 0)
        return -1;
    format(wifi.ssid, sizeof wifi.ssid, "%s", ssid);
    wifi.have_pass = pass && *pass;
    wifi.changes++;
    return 0;
}

int wifi_saved(int i, char *ssid, int *have_pass)
{
    if (i < 0 || i >= wnets.n)
        return 0;
    lib_strcpy(ssid, wnets.net[i].ssid);
    *have_pass = wnets.net[i].pass[0] != 0;
    return 1;
}

int wifi_saved_pass(const char *ssid, char *pass)
{
    int i = wnets_find(&wnets, ssid);

    if (i >= 0)
        lib_strcpy(pass, wnets.net[i].pass);
    return i >= 0;
}

int wifi_save(const char *ssid, const char *pass)
{
    wifi.changes++;
    return wnets_put(&wnets, ssid, pass) < 0 ? -1 : 0;
}

int wifi_join_saved(const char *ssid)
{
    int i = wnets_find(&wnets, ssid);

    return i >= 0 && !wifi_set_network(wnets.net[i].ssid, wnets.net[i].pass);
}

void wifi_forget(const char *ssid)
{
    char name[WIFI_SSID_MAX + 1];

    format(name, sizeof name, "%s", ssid);
    wnets_forget(&wnets, name);
    if (!__builtin_strcmp(wifi.ssid, name))
        wifi.ssid[0] = wifi.have_pass = 0;
    wifi.changes++;
}

void wifi_scan(void)
{
    static const struct wifi_net nets[] = {
        { "SHACK", -48, 1, 6 }, { "FIELD-DAY", -63, 1, 11 }, { "guest", -77, 0, 1 },
    };

    if (!wifi.on)
        return;
    wifi.scan_n = (int)(sizeof nets / sizeof nets[0]);
    for (int i = 0; i < wifi.scan_n; i++)
        wifi.scan[i] = nets[i];
    wifi.changes++;
}

int wifi_scanning(void)
{
    return 0;
}

int wifi_scan_possible(void)
{
    return wifi.on;
}

void wifi_set_console(int on, const char *pass)
{
    wifi.console_on = !!on;
    if (pass)
        wifi.console_has_pass = *pass != 0;
    wifi.changes++;
}

void wifi_set_power_save(int on)
{
    wifi.power_save = !!on;
    wifi.changes++;
}

/* TCI (wifi/tci_server.c): the simulator serves no TCI; the switch only */
void wifi_set_tci(int on)
{
    (void)on;
    wifi.changes++;
}

void wifi_say_status(void)
{
    say("wifi: simulator, %s\n", wifi.on ? "on, no network" : "off");
}

/* no network: every client says so */
void udp_peer_open(const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
}

void udp_peer_close(void)
{
}

int udp_peer_send(const void *p, int n)
{
    return -1;
}

int udp_peer_idle(void)
{
    return 1;
}

void udp_peer_info(struct udp_peer_info *i)
{
    *i = (struct udp_peer_info){ .state = UDPP_NO_NET };
}

int udp_peer_open_n(int k, const char *host, uint32_t ip, uint16_t port, uint16_t local_port, udp_peer_rx_fn rx)
{
    return 1;
}

void udp_peer_close_n(int k)
{
}

int udp_peer_send_n(int k, const void *p, int n)
{
    return 0;
}

int udp_peer_idle_n(int k)
{
    return 1;
}

void udp_peer_info_n(int k, struct udp_peer_info *i)
{
    udp_peer_info(i);
}

int udp_peer_any(void)
{
    return 1;
}

uint32_t tcp_client_start(const struct tcp_client_job *j)
{
    return 0;
}

enum tcp_client_state tcp_client_result(uint32_t ticket, uint8_t *in, int cap, int *in_n, int *err)
{
    if (in_n)
        *in_n = 0;
    if (err)
        *err = 0;
    return TCPC_NO_NET;
}

void tcp_client_cancel(uint32_t ticket)
{
}

const char *tcp_client_name(enum tcp_client_state s)
{
    return s == TCPC_NO_NET ? "no network (simulator)" : "-";
}

/* drivers/usb.c: no PC on the simulator's USB, so no program has CI-V open (drivers/mod_in.c asks) */
int usb_civ_dtr(void) { return 0; }

/* tcp_stream (Winlink): never a network in the simulator. SIM_ANSWER names
 * a file: every connection opens and answers with its bytes, whatever is
 * asked (WEATHER's radar picture) */
static enum tcp_stream_state stream_st;
static FILE *stream_answer;

int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t utc)
{
    stream_st = TCPS_NO_NET;
    if (getenv("SIM_ANSWER") && (stream_answer = fopen(getenv("SIM_ANSWER"), "rb")))
        stream_st = TCPS_OPEN;
    return 0;
}

/* the root certificates (wifi_roots.h): the simulator's Wi-Fi ON has them,
 * with the row ON; no module, nothing written */
int wifi_roots_wanted(void)
{
    uint8_t b;

    SETTINGS_FIELD(wifi_roots, &b);
    return b != WIFI_ROOTS_OFF;
}

void wifi_roots_status(struct wifi_roots_status *r)
{
    memset(r, 0, sizeof *r);
    r->all = 6;
    r->result = !wifi_roots_wanted() ? WIFI_ROOTS_DISABLED : wifi.on ? WIFI_ROOTS_OK : WIFI_ROOTS_WAITING;
    if (r->result == WIFI_ROOTS_OK && getenv("SIM_ROOTS_GAVE_UP")) {      /* a module that does not keep one of them */
        r->result = WIFI_ROOTS_GAVE_UP;
        r->err = -10322;                 /* a code as the module's are */
    }
    r->present = r->result == WIFI_ROOTS_OK ? 6 : 0;
}

const char *tcp_stream_ca(void) { return 0; }
enum tcp_stream_cert tcp_stream_cert(int err) { return TCPS_CERT_NONE; }
const char *tcp_stream_cert_say(int err) { return ""; }

uint32_t tcp_stream_address(void)
{
    return 0;
}

int tcp_stream_checked(void)
{
    return stream_answer != 0;          /* SIM_ANSWER's; no other opens */
}

enum tcp_stream_state tcp_stream_state(int *err)
{
    if (err)
        *err = 0;
    return stream_st;
}

int tcp_stream_write(const uint8_t *data, int n) { return stream_answer ? n : 0; }
int tcp_stream_read(uint8_t *out, int cap)
{
    int n = stream_answer ? (int)fread(out, 1, (size_t)(cap < 700 ? cap : 700), stream_answer) : 0;

    if (stream_answer && !n)
        stream_st = TCPS_CLOSED;        /* all of it sent */
    return n;
}
int tcp_stream_unsent(void) { return 0; }
void tcp_stream_close(void)
{
    if (stream_answer)
        fclose(stream_answer);
    stream_answer = 0;
    stream_st = TCPS_IDLE;
}

const char *tcp_stream_name(enum tcp_stream_state s)
{
    return s == TCPS_NO_NET ? "no network (simulator)" : "-";
}

int web_listening(void)
{
    return 0;
}

int web_browsers(void)                  /* no web page here: no browser has it open */
{
    return 0;
}

void web_set_hotspot(int (*json)(char *out, int size))
{
}

void web_audio_sample(int16_t s)
{
}
