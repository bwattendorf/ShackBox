/* SET > Display > Start-up Morse: see startup_cw.h. NEVER TRANSMITS:
 * the greeting goes to morse_play's speaker line only (morse_play.h). */
#define LOG_TAG "xmas"
#include "lib.h"
#include "log.h"
#include "apps.h"
#include "dials.h"
#include "gps.h"
#include "morse_play.h"
#include "radio.h"
#include "startup_cw.h"
#include "timeset.h"
#include "tz_clock.h"
#include "utc_clock.h"

int startup_cw_date_ok(int year, int month, int day, int hh, int mm, int offset_q)
{
    int m, day_of, on;

    if (year < 2000 || year > 2099 || month < 1 || month > 12 || day < 1 || day > 31 ||
        hh < 0 || hh > 23 || mm < 0 || mm > 59 || offset_q < -64 || offset_q > 64)
        return 0;
    /* +-16 h at most: the local date is UTC's, the day before or the day
     * after. December 24 to January 1 counted as 24..32 */
    m = hh * 60 + mm + offset_q * 15;
    on = m < 0 ? -1 : m >= 1440 ? 1 : 0;
    day_of = month == 12 ? day + on : month == 1 ? 31 + day + on : 0;
    return day_of >= 24 && day_of <= 32;
}

int startup_cw_chip_ok(uint32_t t, int raw, int tz_known, int offset_q)
{
    struct timeset_tm c;
    int lo = offset_q, hi = offset_q;

    if (!tz_known)
        lo = -48, hi = 56;              /* every zone there is: UTC-12 .. UTC+14 */
    if (raw) {                          /* it may be local time already */
        lo = lo < 0 ? lo : 0;
        hi = hi > 0 ? hi : 0;
    }
    timeset_civil(t, &c);               /* the days run on: both ends in, all between are */
    return startup_cw_date_ok(c.year, c.month, c.day, c.hh, c.mm, lo) &&
           startup_cw_date_ok(c.year, c.month, c.day, c.hh, c.mm, hi);
}

int startup_cw_on(const struct settings *s)
{
    return s->startup_cw != STARTUP_CW_OFF;
}

/* a character of the Morse set the side tone plays (shackbox-modes'
 * crates/cw morse.rs), as a capital; 0 if none */
static char morse_char(char c)
{
    static const char punct[] = ".,?/=+-'\":@()!&";

    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    if ((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9'))
        return c;
    for (const char *p = punct; *p; p++)
        if (*p == c)
            return c;
    return 0;
}

/* 1 if @p starts with the token (any case) */
static int is_token(const char *p)
{
    static const char t[] = STARTUP_CW_TOKEN;

    for (int i = 0; t[i]; i++) {
        char c = p[i];

        if (c >= 'a' && c <= 'z')
            c = (char)(c - 'a' + 'A');
        if (c != t[i])
            return 0;
    }
    return 1;
}

int startup_cw_clean(const char *in, char *out, int size)
{
    int n = 0, space = 0;

    if (size <= 0)
        return 0;
    while (in && *in) {
        const char *put;
        int len, tok = is_token(in);
        char c = tok ? 0 : morse_char(*in);

        if (*in == ' ' || (!tok && !c)) {
            space |= *in == ' ' && n > 0;   /* none at the start; one between words */
            in++;
            continue;                   /* (not in the set: left out) */
        }
        put = tok ? STARTUP_CW_TOKEN : &c;
        len = tok ? (int)sizeof STARTUP_CW_TOKEN - 1 : 1;
        if (n + space + len > size - 1)
            break;                      /* full: never half a token */
        if (space)
            out[n++] = ' ';
        space = 0;
        memcpy(out + n, put, len);
        n += len;
        in += len;
    }
    out[n] = 0;
    return n;
}

void startup_cw_mycall(const struct settings *s, char *out, int size)
{
    char raw[sizeof s->ft8_call + 1];
    const char *c = s->ft8_call[0] ? s->ft8_call : s->my_call;  /* as KEYER's {MYCALL} (kmem_ui.c ctx) */
    int n = 0;

    for (; n < (int)sizeof s->ft8_call && c[n]; n++)
        raw[n] = c[n];
    raw[n] = 0;
    for (int i = 0; raw[i]; i++)
        if (raw[i] == '{' || raw[i] == '}')
            raw[i] = ' ';               /* a call never makes a token */
    startup_cw_clean(raw, out, size);
}

void startup_cw_store(struct settings *s, const char *typed)
{
    char t[sizeof s->startup_cw_text];

    memset(s->startup_cw_text, 0, sizeof s->startup_cw_text);
    if (startup_cw_clean(typed, t, sizeof t) && strcmp(t, STARTUP_CW_DEFAULT))
        memcpy(s->startup_cw_text, t, strlen(t));   /* the default kept as "" */
}

void startup_cw_stored(const struct settings *s, char *out, int size)
{
    char raw[sizeof s->startup_cw_text + 1];

    memcpy(raw, s->startup_cw_text, sizeof s->startup_cw_text);
    raw[sizeof s->startup_cw_text] = 0;
    if (!startup_cw_clean(raw, out, size))
        startup_cw_clean(STARTUP_CW_DEFAULT, out, size);
}

void startup_cw_text(const struct settings *s, char *out, int size)
{
    char tmpl[STARTUP_CW_MAX + 1], call[16], x[STARTUP_CW_PLAY_MAX + 1];
    int n = 0;

    startup_cw_stored(s, tmpl, sizeof tmpl);
    startup_cw_mycall(s, call, sizeof call);
    for (const char *p = tmpl; *p && n < (int)sizeof x - 1;) {
        if (!is_token(p)) {
            x[n++] = *p++;
            continue;
        }
        p += sizeof STARTUP_CW_TOKEN - 1;
        if (call[0]) {
            for (int i = 0; call[i] && n < (int)sizeof x - 1; i++)
                x[n++] = call[i];
            continue;
        }
        /* no call set: the token goes, and a "DE" just before it too */
        while (n > 0 && x[n - 1] == ' ')
            n--;
        if (n >= 2 && x[n - 2] == 'D' && x[n - 1] == 'E' && (n == 2 || x[n - 3] == ' '))
            n -= 2;
    }
    x[n] = 0;
    if (!startup_cw_clean(x, out, size))
        startup_cw_clean(STARTUP_CW_FALLBACK, out, size);
}

enum startup_cw_why startup_cw_why_not(const struct startup_cw_in *in)
{
    if (in->setting == STARTUP_CW_OFF)
        return SCW_OFF;
    if (in->from_app)
        return SCW_APP;
    if (in->touched)
        return SCW_TOUCHED;
    if (!in->clock_ok)
        return SCW_NO_CLOCK;
    if (!startup_cw_date_ok(in->year, in->month, in->day, in->hh, in->mm, in->offset_q))
        return SCW_NOT_XMAS;
    if (in->af <= 0)
        return SCW_MUTED;
    if (in->headset_only)
        return SCW_HEADSET;
    return SCW_PLAY;
}

const char *startup_cw_why_text(enum startup_cw_why why)
{
    switch (why) {
    case SCW_PLAY:     return "played";
    case SCW_OFF:      return "OFF in SET > Display";
    case SCW_APP:      return "back from an app, not a power-up";
    case SCW_NO_CLOCK: return "no time from the GPS, no sure date from the clock chip";
    case SCW_NOT_XMAS: return "not December 24 to January 1 here";
    case SCW_MUTED:    return "AF gain 0";
    case SCW_HEADSET:  return "the audio on the Bluetooth headset alone";
    case SCW_TOUCHED:  return "a key, dial or touch first";
    case SCW_BUSY:     return "the Morse line in use";
    }
    return "?";
}

/* ------------------------------------------------------------ the gui task */

static struct {
    enum startup_cw_state state;
    enum startup_cw_why why;
    int up;                             /* the radio seen up, at up_ms */
    uint32_t up_ms;
    int touched;
} sc;

enum startup_cw_state startup_cw_state(void)
{
    return sc.state;
}

enum startup_cw_why startup_cw_last_why(void)
{
    return sc.why;
}

int startup_cw_playing(void)
{
    return sc.state == SCW_S_PLAYING;
}

static void done(enum startup_cw_why why)
{
    sc.state = SCW_S_DONE;
    sc.why = why;
    if (why != SCW_PLAY)
        LOGI("start-up Morse not played: %s", startup_cw_why_text(why));
}

void startup_cw_input(const struct input_event *e)
{
    if (e->type == INPUT_DIAL && e->id == DIAL_AF)
        return;
    if (sc.state == SCW_S_WAIT) {
        sc.touched = 1;
    } else if (sc.state == SCW_S_PLAYING) {
        morse_play_stop();              /* at once: the text dropped, the tone faded */
        sc.state = SCW_S_DONE;
        LOGI("start-up Morse stopped by a key, dial or touch");
    }
}

static void start(uint32_t now)
{
    struct settings s;
    struct startup_cw_in in;
    struct morse_tone t;
    struct utc_now u;
    char text[STARTUP_CW_MAX + 1];
    struct handover h;
    enum startup_cw_why why;

    settings_get(&s);
    memset(&in, 0, sizeof in);
    in.setting = s.startup_cw;
    in.from_app = apps_back(&h);
    in.af = radio.volume;
    in.headset_only = radio_af_is_bt();
    in.clock_ok = timeset_ok(&gps, now);
    in.year = gps.year;
    in.month = gps.month;
    in.day = gps.day;
    in.hh = gps.hh;
    in.mm = gps.mm;
    in.offset_q = tz_clock_offset_q();
    in.touched = sc.touched;
    if (!in.clock_ok && utc_clock_get(&u) && startup_cw_chip_ok(u.unix_s, u.src == UTC_CHIP_RAW, tz_clock_known(),
                                                                in.offset_q)) {
        struct timeset_tm c;            /* the clock chip: only when the date is sure */

        timeset_civil(u.unix_s, &c);
        in.year = c.year, in.month = c.month, in.day = c.day, in.hh = c.hh, in.mm = c.mm;
        if (!tz_clock_known())
            in.offset_q = 0;
        in.clock_ok = 1;
    }
    why = startup_cw_why_not(&in);
    if (why == SCW_NO_CLOCK && now - sc.up_ms < STARTUP_CW_CLOCK_WAIT_MS)
        return;                         /* the GPS's time may come yet */
    if (why != SCW_PLAY) {
        done(why);
        return;
    }
    startup_cw_text(&s, text, sizeof text);
    memset(&t, 0, sizeof t);
    t.wpm = STARTUP_CW_WPM;
    t.weight = 50;
    t.pitch = radio_key.pitch;          /* the CW pitch setting (MULTI's), 300..900 Hz */
    t.volume = STARTUP_CW_VOLUME;
    t.rise_ms = 5;
    if (morse_play_greet(text, &t)) {
        done(SCW_BUSY);                 /* the line taken (the MORSE page open) */
        return;
    }
    sc.state = SCW_S_PLAYING;
    sc.why = SCW_PLAY;
    LOGI("start-up Morse: \"%s\" at %d WPM, %d Hz", text, t.wpm, t.pitch);
}

void startup_cw_poll(uint32_t now)
{
    switch (sc.state) {
    case SCW_S_WAIT:
        if (!radio.hz)
            return;                     /* the radio not up (tuned) yet */
        if (!sc.up) {
            sc.up = 1;
            sc.up_ms = now;
        }
        if (now - sc.up_ms < STARTUP_CW_SETTLE_MS)
            return;
        start(now);
        break;
    case SCW_S_PLAYING:
        if (radio_tx.on) {              /* morse_play has gone quiet already; not again after */
            morse_play_stop();
            sc.state = SCW_S_DONE;
        } else if (!morse_play_greeting()) {
            sc.state = SCW_S_DONE;      /* played to the end, or cut by the PTT or the paddle */
        }
        break;
    case SCW_S_DONE:
        break;
    }
}
