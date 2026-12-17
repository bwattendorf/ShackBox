/* Emergency mode logic for ShackBox (shackbox-modes, crates/emergency and
 * crates/shackbox-ffi/src/emergency_if.rs). Format of the net list file
 * and the rules: docs/EMERGENCY.md.
 *
 * Five parts:
 *   - activation: N quick presses of one key (4 or 5) open a confirm
 *     screen; a long hold (power-off, hold-POWER-for-stock) never counts;
 *     an unanswered screen cancels itself; a confirm in the first second is
 *     ignored, so the end of a pocket-press burst cannot confirm.
 *   - net list: the operator's CSV file from the card, checked strictly;
 *     the first problem comes back with its line and field. Nothing preset.
 *   - net log: check-ins and messages with UTC time, as ADIF records and
 *     as text lines for the card. 64 entries in RAM, never overwritten:
 *     a full log refuses (save and clear).
 *   - battery: minutes left from level samples, "unknown" until enough
 *     data; draw figures for a power-saving profile come from the caller
 *     (measure them on the radio; none are built in).
 *   - ICS-213 general message: checks and a plain-text rendering.
 *
 * Nothing here transmits, and no call here changes the transmit switch,
 * the power cap or any transmit setting: entering emergency mode only
 * returns what to change on screen and in power use. PC-tested only; the
 * key driver, the screens and real battery figures are not done.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_EMERGENCY_H
#define SHACKBOX_EMERGENCY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------ activation */

struct sbx_emg_config {
    uint8_t presses;             /* 4 or 5 */
    uint8_t reserved[3];
    uint32_t window_ms;          /* first to last press start, at most */
    uint32_t max_press_ms;       /* longer is a hold: never counts, clears the run */
    uint32_t max_gap_ms;         /* release to next press, at most */
    uint32_t debounce_ms;        /* edges this close to the last one are bounce */
    uint32_t confirm_timeout_ms; /* unanswered screen cancels (2000..60000) */
    uint32_t confirm_arm_ms;     /* a confirm sooner than this is ignored */
};

struct sbx_emg_effects {         /* what to change on entering (1 = yes) */
    uint8_t dim_screen;
    uint8_t power_save;
    uint8_t load_net_list;
    uint8_t open_log;
    uint8_t show_battery;
    uint8_t reserved[3];
};

/* NULL: defaults (5 presses in 3000 ms, press <= 400 ms, gap <= 800 ms,
 * 15 ms bounce, cancel after 10000 ms, ignore confirm for 1000 ms).
 * 0 ok, -1 presses not 4 or 5, -2 times refused (old settings kept). */
int sbx_emg_init(const struct sbx_emg_config *cfg);
/* A key edge (down 1, up 0). 1: show the confirm screen. */
int sbx_emg_key(uint32_t t_ms, int down);
/* Every ~100 ms. 1: the confirm screen timed out, close it. */
int sbx_emg_tick(uint32_t t_ms);
/* Confirm pressed. 0 entered (out filled, may be NULL), -1 no screen,
 * -2 too soon (still asking), -3 timed out (back to normal). */
int sbx_emg_confirm(uint32_t t_ms, struct sbx_emg_effects *out);
int sbx_emg_cancel(void);        /* 1 if a screen was closed */
int sbx_emg_leave(void);         /* 1 if emergency mode was on */
int sbx_emg_state(void);         /* 0 normal, 1 confirm screen, 2 emergency */

/* ------------------------------------------------------------ net list */

struct sbx_emg_error {
    uint32_t line;    /* net list: 1-based line; ICS-213: 0 */
    uint8_t field;    /* net list: 1-based field, 0 whole line; ICS-213: block 1..10 */
    uint8_t kind;     /* net list: SBX_EMG_NET_E_*; ICS-213: see sbx_emg_ics213_render */
    uint16_t reserved;
};

#define SBX_EMG_NET_E_NO_HEADER          1
#define SBX_EMG_NET_E_BAD_HEADER         2
#define SBX_EMG_NET_E_LINE_TOO_LONG      3
#define SBX_EMG_NET_E_FIELD_COUNT        4
#define SBX_EMG_NET_E_QUOTE              5
#define SBX_EMG_NET_E_NOT_PRINTABLE      6
#define SBX_EMG_NET_E_BAD_NAME           7
#define SBX_EMG_NET_E_DUPLICATE_NAME     8
#define SBX_EMG_NET_E_BAD_FREQUENCY      9
#define SBX_EMG_NET_E_BAD_MODE          10
#define SBX_EMG_NET_E_BAD_TONE          11
#define SBX_EMG_NET_E_TONE_NOT_ALLOWED  12
#define SBX_EMG_NET_E_BAD_OFFSET        13
#define SBX_EMG_NET_E_OFFSET_NOT_ALLOWED 14
#define SBX_EMG_NET_E_BAD_SCHEDULE      15
#define SBX_EMG_NET_E_TOO_MANY_NETS     16

struct sbx_emg_net {
    uint32_t freq_hz;
    int32_t offset_hz;     /* 0 simplex */
    uint16_t tone_dhz;     /* CTCSS in 0.1 Hz, 0 none */
    uint8_t mode;          /* see sbx_emg_mode_name */
    uint8_t reserved;
    char name[18];         /* NUL-terminated */
    char schedule[34];     /* NUL-terminated note, may be "" */
};

/* The file's bytes. Number of nets (up to 32), or -1 with err filled
 * (err may be NULL); after an error the list is empty. */
int sbx_emg_nets_load(const uint8_t *data, uint32_t len, struct sbx_emg_error *err);
int sbx_emg_nets_count(void);
int sbx_emg_net_get(uint32_t i, struct sbx_emg_net *out);  /* 0, or -1 */
/* 0 FM, 1 NFM, 2 AM, 3 USB, 4 LSB, 5 CW, 6 RTTY, 7 DV, 8 DMR, 9 YSF,
 * 10 P25, 11 NXDN, 12 M17, 13 PKT; "" for others. */
const char *sbx_emg_mode_name(uint8_t code);

/* ------------------------------------------------------------ net log */

struct sbx_emg_entry {
    uint32_t date;         /* UTC YYYYMMDD */
    uint32_t time;         /* UTC HHMMSS */
    uint32_t freq_hz;      /* 0 unknown */
    uint8_t source;        /* 0 GPS time, 1 the radio's clock */
    uint8_t mode;          /* mode code as above */
    uint8_t kind;          /* 0 check-in, 1 check-out, 2 routine, 3 welfare,
                              4 priority, 5 emergency, 6 note */
    uint8_t reserved;
    const char *station;   /* the other station's call */
    const char *net;       /* up to 16, may be NULL */
    const char *text;      /* up to 64, may be NULL */
};

void sbx_emg_log_set_call(const char *call);  /* our call, STATION_CALLSIGN */
/* Entry number (1-based), or -1 bad date, -2 bad time, -3 bad call,
 * -4 full (save and clear), -5 text too long or not printable,
 * -6 bad code. */
int sbx_emg_log_add(const struct sbx_emg_entry *e);
int sbx_emg_log_count(void);
void sbx_emg_log_clear(void);  /* RAM only; the card file is not touched */
/* NUL-terminated; return the length, -1 no such entry, -2 cap too small. */
int sbx_emg_log_adif_header(char *buf, uint32_t cap);
int sbx_emg_log_adif(uint32_t i, char *buf, uint32_t cap);
int sbx_emg_log_text(uint32_t i, char *buf, uint32_t cap);

/* ------------------------------------------------------------ battery */

void sbx_emg_batt_reset(void);
/* t_s: seconds from any fixed start (backwards starts over);
 * permille 0..1000 (a rise means charging: starts over). */
void sbx_emg_batt_sample(uint32_t t_s, uint16_t permille);
/* 0 unknown (not enough data), 1 charging, 2 at least *minutes,
 * 3 about *minutes left. minutes may be NULL. */
int sbx_emg_batt_estimate(uint32_t *minutes);
/* Minutes at a new draw (both draws measured by the operator):
 * 0 and *out, or -1 if a draw is 0. */
int sbx_emg_batt_scale(uint32_t minutes, uint32_t draw_now_ma, uint32_t draw_new_ma,
                       uint32_t *out);

/* ------------------------------------------------------------ ICS-213 */

struct sbx_emg_ics213 {          /* strings NUL-terminated or NULL (empty) */
    const char *incident;        /* 1, optional, up to 40 */
    const char *to_name;         /* 2, name or position required, 40 each */
    const char *to_position;
    const char *from_name;       /* 3, likewise */
    const char *from_position;
    const char *subject;         /* 4, required, up to 60 */
    const char *message;         /* 7, required, up to 1000 */
    const char *approved_name;   /* 8, optional */
    const char *approved_position;
    const char *reply;           /* 9, optional, up to 1000 */
    const char *replied_name;    /* 10, needed with a reply */
    const char *replied_position;
    uint32_t date;               /* 5, YYYYMMDD */
    uint32_t reply_date;         /* 10, YYYYMMDD with a reply, else 0 */
    uint16_t time;               /* 6, HHMM */
    uint16_t reply_time;         /* 10, HHMM with a reply, else 0 */
};

/* Plain text, lines at most width (40..120), CR LF if crlf, NUL-terminated.
 * Length, or -1 form error (err: field = block, kind 1 missing, 2 not a
 * real date/time, 3 reply and replied-by do not match, 4 text too long or
 * not printable), -2 bad width, -3 cap too small. Sends nothing. */
int sbx_emg_ics213_render(const struct sbx_emg_ics213 *f, uint8_t width, int crlf,
                          char *buf, uint32_t cap, struct sbx_emg_error *err);

#ifdef __cplusplus
}
#endif

#endif
