/* SET > System Check's lines: see sys_check.h */
#include "sys_check.h"
#include "../dsp/codec_pick.h"
#include "dsp.h"
#include "lib.h"

static void row(struct sys_check_row *r, int state, const char *text)
{
    r->state = state;
    format(r->text, sizeof r->text, "%s", text);
}

/* "FPGA   ok, SD, 123 bytes" without its name */
static const char *after_name(const char *s)
{
    while (*s && *s != ' ')
        s++;
    while (*s == ' ')
        s++;
    return s;
}

static void part(struct sys_check_row *r, int state, const char *line)
{
    row(r, state == DSP_GOOD ? SC_GOOD : state == DSP_BAD ? SC_BAD : SC_WAIT, after_name(line ? line : ""));
}

static void codec(const struct sys_check_in *in, struct sys_check_row *r)
{
    static const char *const name[2] = { "USB", "speaker" };

    if (in->codec < 0) {
        row(r, SC_WAIT, "not asked");
        return;
    }
    if (!in->codec) {
        row(r, SC_BAD, "no answer");
        return;
    }
    if (!(in->codec_word & CS_PROBED)) {
        row(r, SC_NOTE, "found by a pin only");
        return;
    }
    for (int k = 0; k < 2; k++)
        if ((in->codec_word >> CS_SHIFT(k)) & CP_NONE) {
            format(r->text, sizeof r->text, "the %s chip does not answer", name[k]);
            r->state = SC_BAD;
            return;
        }
    for (int k = 0; k < 2; k++)
        if ((in->codec_word >> CS_SHIFT(k)) & (CP_DISAGREE | CP_BOTH)) {
            format(r->text, sizeof r->text, "the %s chip: an unclear answer", name[k]);
            r->state = SC_NOTE;
            return;
        }
    row(r, SC_GOOD, "both answer");
}

void sys_check_rows(const struct sys_check_in *in, struct sys_check_row *r)
{
    int late = in->up_ms >= SC_START_MS;

    for (int i = 0; i < SC_N; i++)
        row(&r[i], SC_WAIT, "...");
    if (in->card_bad)
        row(&r[SC_CARD], SC_BAD, "fake or failing: copy your files off");
    else if (in->card_open)
        row(&r[SC_CARD], SC_GOOD, in->card_info ? in->card_info : "");
    else if (!in->card_present)
        row(&r[SC_CARD], SC_NOTE, "no card in the slot");
    else if (late)
        row(&r[SC_CARD], SC_BAD, in->card_info && in->card_info[0] ? in->card_info : "not read");

    part(&r[SC_FLASH], in->dsp_state[0], in->dsp_line[0]);
    part(&r[SC_FPGA], in->dsp_state[1], in->dsp_line[1]);
    part(&r[SC_DSP], in->dsp_state[2], in->dsp_line[2]);
    if (r[SC_DSP].state == SC_GOOD && !in->dsp_ours) {
        row(&r[SC_DSP], SC_NOTE, "runs Icom's program, not DSPPROG.BIN");
        row(&r[SC_CODEC], SC_WAIT, "not asked");
    } else {
        codec(in, &r[SC_CODEC]);
    }

    if (in->tx)
        row(&r[SC_RX], SC_WAIT, "transmitting");
    else if (in->rx_words && in->rx_quiet_ms < 3000)
        row(&r[SC_RX], SC_GOOD, "data arriving");
    else if (in->rx_words)
        row(&r[SC_RX], SC_NOTE, "no new data for some seconds");
    else if (late)
        row(&r[SC_RX], SC_BAD, "no data since the start");

    if (!in->charger_ok) {
        if (late)
            row(&r[SC_BATT], SC_BAD, "the charger chip does not answer");
    } else if (in->no_battery) {
        row(&r[SC_BATT], SC_NOTE, "no battery seen");
    } else if (in->percent >= 0 && in->vbat_mv > 0) {
        int n = format(r[SC_BATT].text, SC_TEXT, "%d%%, %d.%02d V", in->percent, in->vbat_mv / 1000,
                       in->vbat_mv % 1000 / 10);

        if (in->r_mohm > 0 && n > 0 && n < SC_TEXT)     /* what the voltage falls by under load */
            format(r[SC_BATT].text + n, SC_TEXT - n, ", inside about %d mOhm", in->r_mohm);
        r[SC_BATT].state = in->percent < 10 ? SC_NOTE : SC_GOOD;
    }

    if (!in->gps_on)
        row(&r[SC_GPS], SC_WAIT, "off");
    else if (in->gps_fix) {
        format(r[SC_GPS].text, SC_TEXT, "position found, %d satellites", in->gps_sats);
        r[SC_GPS].state = SC_GOOD;
    } else if (in->gps_answering)
        row(&r[SC_GPS], SC_GOOD, "answers, no position yet");
    else if (late)
        row(&r[SC_GPS], SC_NOTE, "no answer yet");
}

int sys_check_bad(const struct sys_check_row *r, int *first)
{
    int n = 0;

    *first = -1;
    for (int i = 0; i < SC_N; i++)
        if (r[i].state == SC_BAD && !n++)
            *first = i;
    return n;
}
