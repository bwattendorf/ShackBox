/* The radio kit on the IC-705: see kit_radio.h. The one file (with
 * app_kit.c) a port to another radio writes again. ShackBox itself links
 * it too, for the pages' parts it shares with the apps (app/dig_ui.c). */
#include "kit_radio.h"
#include "radio.h"

_Static_assert(KIT_LSB == (int)RADIO_LSB && KIT_USB == (int)RADIO_USB && KIT_CW == (int)RADIO_CW && KIT_CWR == (int)RADIO_CWR &&
               KIT_RTTY == (int)RADIO_RTTY && KIT_AM == (int)RADIO_AM && KIT_FM == (int)RADIO_FM && KIT_WFM == (int)RADIO_WFM,
               "the kit's modes are the radio's numbers");
_Static_assert(KIT_DISC_12K5 == (int)RADIO_DMR && KIT_DISC_6K25 == (int)RADIO_NXDN48, "the digital modes' receive paths");

#define RECEIVERS 1                     /* the IC-705: one */

#define WIDE 0x100                      /* KIT_DISC_25K: the radio's mode is the low byte */
_Static_assert(KIT_DISC_25K == ((int)RADIO_DMR | WIDE), "the wide path is DMR's");

static void (*volatile taker[RECEIVERS])(int16_t s);

static int there(int rx)
{
    return rx >= 0 && rx < RECEIVERS;
}

int kit_rx_count(void)
{
    return RECEIVERS;
}

int kit_rx_get(int rx, struct kit_rx *out)
{
    *out = (struct kit_rx){ .s_db = KIT_S_NONE };
    if (!there(rx))
        return -1;
    out->up = radio.hz != 0;            /* 0 before the first radio_set (radio.h) */
    out->hz = radio_want_hz ? radio_want_hz : radio.hz;
    out->mode = radio_want_mode >= 0 ? radio_want_mode : radio.mode;
    if (radio_link_wide && out->mode == RADIO_DMR)
        out->mode |= WIDE;
    if (out->up && radio.smeter >= 0)
        out->s_db = radio_smeter_db(radio.smeter);
    out->open = radio.squelch_open != 0;
    out->cw_pitch = radio_key.pitch > 0 ? radio_key.pitch : 600;
    out->volume = radio_want_volume >= 0 ? radio_want_volume : radio.volume;
    out->rf_gain = radio_want_rf_gain >= 0 ? radio_want_rf_gain : radio.rf_gain;
    out->sql = radio.sql;
    out->att = !radio_func_ok(RADIO_FUNC_ATT, radio.mode) ? -1 : radio.preamp == RADIO_ATT;
    return 0;
}

int kit_rx_can(int rx, uint32_t hz, int mode)
{
    if (!there(rx))
        return 0;
    if (mode == KIT_MODE_KEEP)
        mode = radio_want_mode >= 0 ? radio_want_mode : radio.mode;
    if (mode == KIT_DISC_25K)
        mode = RADIO_DMR;
    return radio_can_tune(hz) && radio_mode_ok(mode, hz);
}

int kit_rx_tune(int rx, uint32_t hz, int mode)
{
    if (!kit_rx_can(rx, hz, mode))
        return -1;
    /* the mode kept, and none asked for: off a code plug channel the
       operator's own (radio.c) */
    if (mode != KIT_MODE_KEEP)
        radio_link_wide = mode == KIT_DISC_25K;
    radio_request(hz, mode == KIT_MODE_KEEP ? -1 : mode & ~WIDE);
    return 0;
}

int kit_rx_volume(int rx, int v)
{
    if (!there(rx) || v < 0 || v > 255)
        return -1;
    radio_want_volume = v;
    return 0;
}

int kit_rx_sql(int rx, int v)
{
    if (!there(rx) || v < 0 || v > 255)
        return -1;
    radio_sql(v);
    return 0;
}

int kit_rx_rf_gain(int rx, int gain)
{
    if (!there(rx) || gain < 0 || gain > 255)
        return -1;
    radio_want_rf_gain = gain;
    return 0;
}

int kit_rx_att(int rx, int on)
{
    if (!there(rx) || !radio_func_ok(RADIO_FUNC_ATT, radio.mode))
        return -1;
    radio_want_preamp = on ? RADIO_ATT : RADIO_PAMP_OFF;
    return 0;
}

int kit_rx_audio(int rx, void (*take)(int16_t s))
{
    if (!there(rx))
        return -1;
    taker[rx] = take;
    radio_audio_use(RADIO_AUDIO_RXAPP, take != 0);
    return 0;
}

void kit_rx_sample(int rx, int16_t s)
{
    void (*take)(int16_t) = there(rx) ? taker[rx] : 0;

    if (take)
        take(s);
}

const char *kit_mode_name(int mode)
{
    static const char *const names[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM", "DV", "DMR", "YSF",
                                         "P25", "M17", "NXDN48", "NXDN96", "RTTY-R", "FDV" };

    _Static_assert(sizeof names / sizeof names[0] == RADIO_MODES, "a name a mode");
    mode &= mode == KIT_DISC_25K ? ~WIDE : ~0;
    return mode >= 0 && mode < RADIO_MODES ? names[mode] : "";
}

int kit_mode_channel(int mode)
{
    return mode == RADIO_FM || RADIO_MODE_DV(mode) || mode == KIT_DISC_25K;
}
