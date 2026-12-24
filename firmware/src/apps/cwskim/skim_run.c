/* CWSKIM.BIN's work: see skim_run.h */
#include <string.h>
#include "radio.h"
#include "shackbox_skim.h"
#include "shackbox_skimalert.h"
#include "skim_run.h"

static struct {
    int on;
    uint32_t samples;                   /* 12 kHz samples decoded */
    int n_spots, watch;
    struct skim_spot_line spot[SKIM_SPOTS];
    uint32_t spots, alerts;
    struct skim_spot_line last_alert;
} r;

int skim_run_start(void)
{
    int watch = r.watch;

    memset(&r, 0, sizeof r);
    r.watch = watch;
    sbx_skimalert_reset();
    if (sbx_skim_start(12000))
        return -1;
    r.on = 1;
    return 0;
}

void skim_run_stop(void)
{
    sbx_skim_stop();
    r.on = 0;
}

static int sep(char c)
{
    return c == ' ' || c == '\t' || c == ',' || c == ';' || c == '\r' || c == '\n';
}

int skim_run_watch(const char *text, int len)
{
    char call[12];
    int i = 0;

    sbx_skimalert_watch_clear();
    while (text && i < len) {
        int n = 0;

        if (text[i] == '#') {           /* a comment, to the line's end */
            while (i < len && text[i] != '\n')
                i++;
            continue;
        }
        if (sep(text[i]) || !text[i]) {
            i++;
            continue;
        }
        while (i < len && text[i] && !sep(text[i]) && text[i] != '#') {
            if (n < (int)sizeof call - 1)
                call[n] = text[i];
            n++;
            i++;
        }
        if (n < (int)sizeof call) {     /* a word too long for a call is not one */
            call[n] = 0;
            sbx_skimalert_watch_add(call);
        }
    }
    r.watch = sbx_skimalert_watch_len();
    return r.watch;
}

/* a spot (or an alert) to the top of the list */
static void add_line(const struct skim_spot_line *l)
{
    if (r.n_spots < SKIM_SPOTS)
        r.n_spots++;
    memmove(&r.spot[1], &r.spot[0], (size_t)(r.n_spots - 1) * sizeof r.spot[0]);
    r.spot[0] = *l;
}

void skim_run_audio(const int16_t *x, int n)
{
    struct sbx_skim_spot sp;

    if (!r.on || !x || n <= 0)
        return;
    sbx_skim_samples(x, n);
    r.samples += (uint32_t)n;
    while (sbx_skim_spot(&sp) == 1) {
        struct sbx_skimalert al;
        struct skim_spot_line l;

        memset(&l, 0, sizeof l);
        memcpy(l.call, sp.call, sizeof l.call);
        l.call[sizeof l.call - 1] = 0;
        l.offset_dhz = sp.offset_dhz;
        l.snr_ddb = sp.snr_ddb;
        l.t_ms = sp.t_ms;
        l.wpm_x10 = sp.wpm_x10;
        r.spots++;
        /* DXCC 0: no country table here, so watch-list alerts only (skim_run.h) */
        if (sbx_skimalert_feed(l.call, 0, sp.offset_dhz, sp.snr_ddb, sp.wpm_x10, sp.t_ms, &al) == 1) {
            l.alert = al.kind;
            r.alerts++;
            r.last_alert = l;
        }
        add_line(&l);
    }
}

void skim_run_view(struct skim_view *v)
{
    int max = sbx_skim_max_channels();

    memset(v, 0, sizeof *v);
    v->n_spots = r.n_spots;
    memcpy(v->spot, r.spot, sizeof v->spot);
    v->spots = r.spots;
    v->alerts = r.alerts;
    v->last_alert = r.last_alert;
    v->watch = r.watch;
    v->audio_ms = (uint32_t)((uint64_t)r.samples * 1000u / 12000u);
    if (!r.on)
        return;
    v->lost = sbx_skim_spots_lost();
    for (int i = 0; i < max && i < SKIM_CHANNELS; i++) {
        struct sbx_skim_channel c;
        struct skim_chan_line *o = &v->chan[v->n_chan];
        int j;

        if (sbx_skim_channel(i, &c) != 1)
            continue;
        o->offset_dhz = c.offset_dhz;
        o->snr_ddb = (int16_t)c.snr_ddb;
        o->wpm_x10 = c.wpm_x10;
        o->keying = c.keying;
        if (sbx_skim_channel_text(i, o->text, (int)sizeof o->text) < 0)
            o->text[0] = 0;
        /* in order of offset, lowest first */
        for (j = v->n_chan; j > 0 && v->chan[j - 1].offset_dhz > o->offset_dhz; j--) {
            struct skim_chan_line t = v->chan[j];

            v->chan[j] = v->chan[j - 1];
            v->chan[j - 1] = t;
        }
        v->n_chan++;
    }
}

int skim_run_next(struct skim_spot_line *out)
{
    struct sbx_skimalert_sig s;
    uint32_t now = (uint32_t)((uint64_t)r.samples * 1000u / 12000u);

    if (sbx_skimalert_next(now, &s) != 1) {
        sbx_skimalert_reset_visited();  /* all visited: round again */
        if (sbx_skimalert_next(now, &s) != 1)
            return 0;
    }
    memset(out, 0, sizeof *out);
    memcpy(out->call, s.call, sizeof out->call);
    out->call[sizeof out->call - 1] = 0;
    out->offset_dhz = s.offset_dhz;
    out->snr_ddb = s.snr_ddb;
    out->t_ms = s.t_ms;
    out->wpm_x10 = s.wpm_x10;
    return 1;
}

uint32_t skim_run_rf(uint32_t hz, int mode, int pitch_hz, int32_t offset_dhz)
{
    int32_t off = (offset_dhz + (offset_dhz >= 0 ? 5 : -5)) / 10;      /* Hz */

    switch (mode) {
    case RADIO_USB:
        return hz + (uint32_t)off;
    case RADIO_LSB:
        return hz - (uint32_t)off;
    case RADIO_CW:                      /* the dial is the carrier heard at the pitch */
        return hz + (uint32_t)(off - pitch_hz);
    case RADIO_CWR:
        return hz - (uint32_t)(off - pitch_hz);
    default:
        return 0;
    }
}
