/* MENU > FIELD > EMERGENCY's logic: see emg.h. Never transmits. */
#include "display.h"
#include "emg.h"
#include "keys.h"
#include "lang.h"
#include "lib.h"
#include "radio.h"
#include "sd_paths.h"
#include "timeset.h"

/* ------------------------------------------------------------ the setting */

int emg_key_of(uint8_t code)
{
    return code == EMG_KEY_CALL5 || code == EMG_KEY_CALL4 ? KEY_CALL : KEY_NONE;
}

int emg_presses_of(uint8_t code)
{
    return code == EMG_KEY_CALL5 ? 5 : code == EMG_KEY_CALL4 ? 4 : 0;
}

uint8_t emg_key_next(uint8_t code)
{
    return code == EMG_KEY_OFF ? EMG_KEY_CALL5 : code == EMG_KEY_CALL5 ? EMG_KEY_CALL4 : EMG_KEY_OFF;
}

/* ------------------------------------------------------------ the quick presses */

int emg_trig_key(struct emg_trig *t, uint8_t code, int key, int down, uint32_t t_ms)
{
    int k = emg_key_of(code);

    if (k == KEY_NONE) {
        t->ready = 0;                   /* OFF: set up again when turned on */
        return -1;
    }
    if (!t->ready || t->code != code) {
        struct sbx_emg_config cfg;

        memset(&cfg, 0, sizeof cfg);    /* the library's defaults, but the presses */
        cfg.presses = (uint8_t)emg_presses_of(code);
        cfg.window_ms = 3000;
        cfg.max_press_ms = 400;
        cfg.max_gap_ms = 800;
        cfg.debounce_ms = 15;
        cfg.confirm_timeout_ms = EMG_CONFIRM_MS;
        cfg.confirm_arm_ms = EMG_ARM_MS;
        if (sbx_emg_init(&cfg))
            return -1;                  /* refused: the key as ever */
        t->code = code;
        t->ready = 1;
        t->down_ms = t->last_ms = t_ms;
    }
    if (key != k)
        return -1;
    if (down)
        t->down_ms = t_ms;
    else if (t_ms == t->down_ms)
        t_ms += EMG_PRESS_MIN;          /* a press sent whole */
    if ((int32_t)(t_ms - t->last_ms) < 0)
        t_ms = t->last_ms;              /* after a press sent whole: never back */
    t->last_ms = t_ms;
    if (sbx_emg_key(t_ms, down) != 1)
        return 0;
    /* the confirm screen is ours (emg_confirm, with the menu's way in
     * too): the library back to waiting for presses */
    sbx_emg_cancel();
    return 1;
}

/* ------------------------------------------------------------ the confirm screen */

void emg_confirm_open(struct emg_confirm *c, uint32_t now)
{
    c->opened = now;
    c->open = 1;
}

int emg_confirm_tick(struct emg_confirm *c, uint32_t now)
{
    if (!c->open || now - c->opened < EMG_CONFIRM_MS)
        return 0;
    c->open = 0;
    return 1;
}

int emg_confirm_yes(struct emg_confirm *c, uint32_t now)
{
    if (!c->open)
        return -1;
    if (emg_confirm_tick(c, now))
        return -3;
    if (now - c->opened < EMG_ARM_MS)
        return -2;
    c->open = 0;
    return 0;
}

void emg_confirm_cancel(struct emg_confirm *c)
{
    c->open = 0;
}

int emg_confirm_secs(const struct emg_confirm *c, uint32_t now)
{
    uint32_t gone = now - c->opened;

    if (!c->open || gone >= EMG_CONFIRM_MS)
        return 0;
    return (int)((EMG_CONFIRM_MS - gone + 999) / 1000);
}

/* ------------------------------------------------------------ entering and leaving */

void emg_enter(struct emg_saved *s, const struct emg_look *now, struct emg_look *set)
{
    s->look = *now;
    s->on = 1;
    s->tuned = 0;
    *set = *now;
    if (now->backlight == DISPLAY_AUTO || now->backlight > EMG_DIM_PCT)
        set->backlight = EMG_DIM_PCT;
    if (!now->saver_min || now->saver_min > EMG_SAVER_MIN)
        set->saver_min = EMG_SAVER_MIN;
}

void emg_tuning(struct emg_saved *s, uint32_t hz, int mode)
{
    if (s->tuned)
        return;                         /* the first tune's: what the page found */
    s->hz = hz;
    s->mode = mode;
    s->tuned = 1;
}

int emg_leave(struct emg_saved *s, struct emg_look *look, uint32_t *hz, int *mode)
{
    int r = 0;

    if (s->on) {
        *look = s->look;
        r |= EMG_BACK_LOOK;
    }
    if (s->tuned) {
        *hz = s->hz;
        *mode = s->mode;
        r |= EMG_BACK_RADIO;
    }
    s->on = s->tuned = 0;
    return r;
}

/* ------------------------------------------------------------ the net list */

static void *work;                      /* the library's list and log, lent: 0 none (emg.h) */

uint32_t emg_work_size(void)
{
    return sbx_emg_work_size();
}

int emg_work_attach(void *mem)
{
    if (!mem || sbx_emg_work_init(mem, sbx_emg_work_size()))
        return -1;
    work = mem;
    return 0;
}

void *emg_work_detach(void)
{
    void *w = work;

    if (w)
        sbx_emg_work_done(w);
    work = 0;
    return w;
}

void *emg_work(void)
{
    return work;
}


int emg_nets_load(const uint8_t *data, uint32_t n, struct sbx_emg_error *err)
{
    int r;

    if (n > EMG_NETS_MAX) {
        sbx_emg_nets_load_in(work, (const uint8_t *)"", 0, 0);     /* the list empty, as after an error */
        if (err) {
            memset(err, 0, sizeof *err);
            err->kind = EMG_E_TOO_BIG;
        }
        return -1;
    }
    r = sbx_emg_nets_load_in(work, data, n, err);
    return r < 0 ? -1 : r;
}

int emg_radio_mode(uint8_t code)
{
    static const int8_t modes[] = {
        RADIO_FM, RADIO_FM, RADIO_AM, RADIO_USB, RADIO_LSB, RADIO_CW, RADIO_RTTY,  /* FM NFM AM USB LSB CW RTTY */
        RADIO_DV, RADIO_DMR, RADIO_YSF, RADIO_P25, RADIO_NXDN48, RADIO_M17,         /* DV DMR YSF P25 NXDN M17 */
        RADIO_FM,                                                                   /* PKT: 1200 bit/s AFSK on FM */
    };

    return code < sizeof modes ? modes[code] : -1;
}

void emg_net_error_text(char *out, int size, const struct sbx_emg_error *err)
{
    static const uint16_t kinds[] = {
        STR_EMG_E_NO_HEADER, STR_EMG_E_BAD_HEADER, STR_EMG_E_LINE_TOO_LONG, STR_EMG_E_FIELD_COUNT,
        STR_EMG_E_QUOTE, STR_EMG_E_NOT_PRINTABLE, STR_EMG_E_BAD_NAME, STR_EMG_E_DUPLICATE_NAME,
        STR_EMG_E_BAD_FREQUENCY, STR_EMG_E_BAD_MODE, STR_EMG_E_BAD_TONE, STR_EMG_E_TONE_NOT_ALLOWED,
        STR_EMG_E_BAD_OFFSET, STR_EMG_E_OFFSET_NOT_ALLOWED, STR_EMG_E_BAD_SCHEDULE, STR_EMG_E_TOO_MANY_NETS,
    };
    const char *what;
    int k = err->kind;

    if (k == EMG_E_TOO_BIG)
        what = tr(STR_EMG_E_TOO_BIG);
    else if (k == EMG_E_NO_FILE)
        what = tr(STR_EMG_E_NO_FILE);
    else if (k == EMG_E_NO_CARD)
        what = tr(STR_EMG_E_NO_CARD);
    else if (k == EMG_E_CARD)
        what = tr(STR_EMG_E_CARD);
    else if (k >= 1 && k <= (int)(sizeof kinds / sizeof kinds[0]))
        what = tr_id(kinds[k - 1]);
    else
        what = tr(STR_EMG_E_OTHER);
    if (err->line && err->field)
        format(out, size, tr(STR_EMG_ERR_LINE_FIELD), EMG_NETS_FILE, (unsigned)err->line, (unsigned)err->field, what);
    else if (err->line)
        format(out, size, tr(STR_EMG_ERR_LINE), EMG_NETS_FILE, (unsigned)err->line, what);
    else
        format(out, size, tr(STR_EMG_ERR_FILE), EMG_NETS_FILE, what);
}

void emg_net_row(char *out, int size, const struct sbx_emg_net *n)
{
    char tone[12], shift[16];
    uint32_t off = (uint32_t)(n->offset_hz < 0 ? -n->offset_hz : n->offset_hz);

    tone[0] = shift[0] = 0;
    if (n->tone_dhz)
        format(tone, sizeof tone, " T%u.%u", (unsigned)(n->tone_dhz / 10), (unsigned)(n->tone_dhz % 10));
    if (n->offset_hz)
        format(shift, sizeof shift, " %c%lu.%03lu", n->offset_hz < 0 ? '-' : '+', (unsigned long)(off / 1000000),
               (unsigned long)(off % 1000000 / 1000));
    format(out, size, "%s  %lu.%06lu %s%s%s", n->name, (unsigned long)(n->freq_hz / 1000000),
           (unsigned long)(n->freq_hz % 1000000), sbx_emg_mode_name(n->mode), tone, shift);
}

/* ------------------------------------------------------------ the battery */

/* a whole number at *@p (spaces around it skipped), up to @max; -1 none */
static int number(const char **p, const char *end, int max)
{
    const char *s = *p;
    int v = 0, digits = 0;

    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    while (s < end && *s >= '0' && *s <= '9') {
        v = v * 10 + (*s++ - '0');
        if (++digits > 6 || v > max)
            return -1;
    }
    while (s < end && (*s == ' ' || *s == '\t'))
        s++;
    *p = s;
    return digits ? v : -1;
}

int emg_curve_parse(struct emg_curve *c, const char *text, uint32_t n)
{
    const char *p = text, *end = text + n;
    int line = 0;

    c->n = 0;
    if (n >= 3 && (uint8_t)p[0] == 0xEF && (uint8_t)p[1] == 0xBB && (uint8_t)p[2] == 0xBF)
        p += 3;                         /* a UTF-8 byte-order mark */
    while (p < end) {
        const char *e = p, *q;
        int mv, pct;

        while (e < end && *e != '\n')
            e++;
        line++;
        q = p;
        p = e < end ? e + 1 : end;
        if (e > q && e[-1] == '\r')
            e--;
        while (q < e && (*q == ' ' || *q == '\t'))
            q++;
        if (q == e || *q == '#')
            continue;
        if (!c->n && e - q == 10 && !strncmp(q, "mv,percent", 10))
            continue;                   /* the header */
        mv = number(&q, e, 30000);
        if (mv < 0 || q >= e || *q != ',')
            goto bad;
        q++;
        pct = number(&q, e, 100);
        if (pct < 0 || q != e)
            goto bad;
        if (c->n >= EMG_CURVE_MAX || (c->n && (mv <= c->mv[c->n - 1] || pct * 10 < c->pm[c->n - 1])))
            goto bad;
        c->mv[c->n] = (uint16_t)mv;
        c->pm[c->n] = (uint16_t)(pct * 10);
        c->n++;
    }
    if (c->n >= 2)
        return c->n;
    line++;                             /* too few points: the end of the file */
bad:
    c->n = 0;
    return -line;
}

int emg_curve_level(const struct emg_curve *c, int mv)
{
    int i;

    if (c->n < 2)
        return -1;
    if (mv <= c->mv[0])
        return c->pm[0];
    if (mv >= c->mv[c->n - 1])
        return c->pm[c->n - 1];
    for (i = 1; mv > c->mv[i]; i++)
        ;
    return c->pm[i - 1] + (c->pm[i] - c->pm[i - 1]) * (mv - c->mv[i - 1]) / (c->mv[i] - c->mv[i - 1]);
}

void emg_batt_text(char *out, int size, int table, int answer, uint32_t minutes)
{
    unsigned h = (unsigned)(minutes / 60), m = (unsigned)(minutes % 60);

    if (!table)
        format(out, size, tr(STR_EMG_BATT_NO_TABLE), EMG_BATT_FILE);
    else if (answer == 1)
        format(out, size, "%s", tr(STR_EMG_BATT_CHARGING));
    else if (answer == 2)
        format(out, size, tr(STR_EMG_BATT_AT_LEAST), h, m);
    else if (answer == 3)
        format(out, size, tr(STR_EMG_BATT_ABOUT), h, m);
    else
        format(out, size, "%s", tr(STR_EMG_BATT_LEARNING));
}

/* ------------------------------------------------------------ the time */

static int leap(int y)
{
    return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

static int month_days(int y, int m)
{
    static const uint8_t days[12] = { 31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31 };

    return m == 2 && leap(y) ? 29 : days[m - 1];
}

int emg_stamp(const struct gps_state *g, uint32_t now, uint32_t *date, uint32_t *time)
{
    int y = g->year, mo = g->month, d = g->day;
    uint32_t s, gone;

    if (!g->time_ok || y < 2020 || y > 2099 || mo < 1 || mo > 12 || d < 1 || d > month_days(y, mo)
        || g->hh < 0 || g->hh > 23 || g->mm < 0 || g->mm > 59 || g->ss < 0 || g->ss > 59)
        return -1;
    gone = (now - g->rmc_ms) / 1000;
    s = (uint32_t)(g->hh * 3600 + g->mm * 60 + g->ss) + gone;
    for (; s >= 86400; s -= 86400) {    /* past midnight: the next days */
        if (++d > month_days(y, mo)) {
            d = 1;
            if (++mo > 12) {
                mo = 1;
                y++;
            }
        }
    }
    *date = (uint32_t)(y * 10000 + mo * 100 + d);
    *time = s / 3600 * 10000 + s / 60 % 60 * 100 + s % 60;
    return g->on && now - g->rmc_ms <= TIMESET_STALE_MS ? 0 : 1;  /* as timeset_ok() */
}
