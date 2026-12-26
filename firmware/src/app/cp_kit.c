/* The code plug channel ShackBox is on, in a card app: see cp_kit.h */
#include "cp_kit.h"
#include "duplex.h"
#include "radio.h"
#include "settings.h"
#include "tone_sql.h"
#include "tx_guard.h"
#include "txfreq.h"

/* radio.c's radio_cp_leave: the radio is off the channel. The settings are
 * the operator's own already: into force */
static void left(void)
{
    struct settings s;
    int f;

    settings_get(&s);
    f = s.vs_filter[RADIO_FM] - 1;
    if (f < 0 || !radio_filter_ok(RADIO_FM, f))
        f = 0;
    tone_cfg_load(&radio_tone, s.tone_mode, s.tone_ctcss, s.tone_dcs, s.tone_dcs_inv);
    duplex_load_dir(s.dup_dir);
    txfreq_set_split(s.split_on == TXF_SAVED_ON);
    txfreq_set_dtx(s.dtx_on == TXF_SAVED_ON);
    radio_filter_before = -1;           /* one asked on the channel, not taken yet; with the leaving: kept */
    if (radio.mode == RADIO_FM)
        radio_filter(f);
    else
        radio_mode_keep(RADIO_FM, f, -1);
    tx_guard_cp_left();                 /* they are in force: on the VFO */
}

int cp_kit_load(const struct launch_in *in)
{
    const struct launch_cp *c = &in->cp;
    struct tx_guard_cp_ch g = {
        .hz = c->hz, .tx_hz = c->tx_hz, .id = c->id, .mode = c->mode, .rx_only = c->rx_only, .rule = c->rule,
        .cc = c->cc, .back = c->back,
    };

    if (!in->has_cp || !c->hz || c->mode >= RADIO_MODES || c->back > RADIO_MODES)
        return 0;
    radio_cp_leave = left;
    tx_guard_cp_put(&g);
    return 1;
}

void cp_kit_start(const struct launch_in *in, int tuned, uint32_t *hz, int *mode)
{
    const struct launch_cp *c = &in->cp;
    struct tx_guard_cp_ch g;

    if (!in->has_cp || !tx_guard_cp_at(c->hz, &g) || (tuned && *hz != c->hz))
        return;                         /* none, or the app starts off it: left at once */
    *hz = c->hz;
    if (!tuned)
        *mode = c->mode;
    tone_cfg_load(&radio_tone, c->tone_mode, c->tone_ctcss, c->tone_dcs, c->tone_dcs_inv);
    duplex_clear();
    if (c->around)
        duplex_set(DUP_SIMPLEX);
    txfreq_set_split(0);
    txfreq_set_dtx(0);
    radio_mode_keep(RADIO_FM, c->narrow ? 1 : 0, -1);
}
