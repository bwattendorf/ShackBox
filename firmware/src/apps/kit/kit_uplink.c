/* An uplink for a card app: see kit_uplink.h */
#define LOG_TAG "uplink"
#include "lib.h"
#include "kit_radio.h"
#include "kit_uplink.h"
#include "log.h"
#include "radio.h"
#include "remote.h"
#include "tone_sql.h"
#include "tx_guard.h"
#include "txfreq.h"

static volatile int unlocked;
static int mode_now = -1, tone_now = -1;

int kit_uplink_locked(void)
{
    return !KIT_UPLINK_BENCHED && !unlocked;
}

int kit_uplink_sending(void)
{
    return radio_tx.on || radio_tx_away;
}

void kit_uplink_hold(void)
{
    tx_guard_sat(TXG_SAT_HOLD, 0, 0, 0);
}

static int tone_index(int dhz)
{
    for (int i = 0; i < TONE_CTCSS_N; i++)
        if (tone_ctcss_dhz[i] == dhz)
            return i;
    return -1;
}

/* the tone and the sideband: only while held */
static void put(int mode, int tone)
{
    struct tone_cfg t = radio_tone;

    t.mode = tone >= 0 ? TONE_TONE : TONE_OFF;
    if (tone >= 0)
        t.ctcss = tone;
    radio_tone = t;
    txfreq_set_split_mode(mode);
    mode_now = mode;
    tone_now = tone;
}

int kit_uplink_set(const struct kit_uplink *u)
{
    uint32_t lo = u->centre_hz - u->half_hz, hi = u->centre_hz + u->half_hz;
    int tone = -1, pct = KIT_UPLINK_BENCHED ? 100 : 1;

    if (kit_uplink_sending()) {         /* on the air: only that it may go on */
        if (tx_guard_sat_how() == TXG_SAT_ON && !kit_uplink_locked())
            tx_guard_sat(TXG_SAT_ON, lo, hi, pct);
        return kit_uplink_locked() ? KIT_UP_LOCKED : KIT_UP_ON;
    }
    if (u->tone_dhz && u->mode == KIT_FM && (tone = tone_index(u->tone_dhz)) < 0) {
        kit_uplink_hold();
        return KIT_UP_TONE;
    }
    if (!tx_guard_sat_segment(u->centre_hz) || u->half_hz > 100000 ||
        tx_guard_band_of(u->hz, u->hz) < 0 || u->hz < lo || u->hz > hi) {
        kit_uplink_hold();
        return KIT_UP_SEGMENT;
    }
    txfreq_set_xband(TXF_XB_ON);
    if (tx_guard_band_of(u->hz, u->hz) != tx_guard_band_of(u->down_hz, u->down_hz) &&
        !txfreq_cross(u->down_hz, u->hz)) {
        kit_uplink_hold();
        return KIT_UP_PAIR;
    }
    if (u->mode != mode_now || tone != tone_now || !txfreq_split()) {
        kit_uplink_hold();
        txfreq_set_dtx(0);
        txfreq_set_split_hz(u->hz);
        txfreq_set_split(1);
        put(u->mode, tone);
    }
    txfreq_set_split_hz(u->hz);
    if (kit_uplink_locked()) {
        kit_uplink_hold();
        return KIT_UP_LOCKED;
    }
    tx_guard_sat(TXG_SAT_ON, lo, hi, pct);
    return KIT_UP_ON;
}

int kit_uplink_cmd(int argc, char **argv)
{
    if (argc == 1 && (same_text(argv[0], "unlock") || same_text(argv[0], "lock"))) {
        if (!remote_local()) {
            say("uplink: the USB console only (not Wi-Fi or Bluetooth)\n");
            return 0;
        }
        unlocked = same_text(argv[0], "unlock");
        if (!unlocked)
            kit_uplink_hold();
        LOGW("satellite uplink %s", unlocked ? "unlocked for the bench, 1 %" : "locked");
    } else if (argc) {
        return CMD_USAGE;
    }
    say("uplink: %s; %lu Hz; %s\n", kit_uplink_locked() ? "locked (not bench-checked)" : "unlocked",
        (unsigned long)txfreq_split_hz(), tx_guard_sat_how() == TXG_SAT_ON ? "the PTT sends there" : "held");
    return 0;
}
