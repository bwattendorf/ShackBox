/* VOX: see vox.h */
#include "vox.h"
#include "tx_guard.h"

static volatile int vox_is;                 /* VOX ON: never at power-on (.bss), never saved */
static const char *volatile vox_note = "";
static volatile int vox_g = VOX_GAIN_DEFAULT, vox_a = VOX_ANTI_DEFAULT, vox_d = VOX_DELAY_DEFAULT;

/* the radio task's */
static struct {
    int mic, spk;                       /* the last reading */
    volatile int fresh;                 /* a reading not yet judged */
    uint32_t age_ms;                    /* since the last reading */
    int above;                          /* readings in a row loud enough to key, while not keyed */
    int hold;                           /* the last reading holds a VOX transmission */
    uint32_t quiet_ms;                  /* keyed: under the holding level this long */
} vst;

static void vox_quiet(void)
{
    vst.above = 0;
    vst.hold = 0;
    vst.quiet_ms = 0;
}

void vox_init(void)
{
    vox_is = 0;
    vox_note = "";
    vox_g = VOX_GAIN_DEFAULT;
    vox_a = VOX_ANTI_DEFAULT;
    vox_d = VOX_DELAY_DEFAULT;
    vst.mic = vst.spk = VOX_LEVEL_NONE;
    vst.fresh = 0;
    vst.age_ms = VOX_STALE_MS;           /* none yet */
    vox_quiet();
}

int vox_set_on(int want, int tx_on, int voice_ok)
{
    if (!want) {
        vox_is = 0;
        vox_note = "";
        return 0;
    }
    if (!tx_on)
        return TXG_TX_OFF;
    if (!voice_ok)
        return TXG_VOX_MODE;
    if (!vox_is) {
        vst.age_ms = 0;                  /* a reading due within VOX_STALE_MS of now */
        vst.fresh = 0;
        vox_quiet();
    }
    vox_note = "";
    vox_is = 1;
    return 0;
}

int vox_on(void)
{
    return vox_is;
}

void vox_off(const char *w)
{
    vox_is = 0;
    vox_note = w ? w : "";
}

const char *vox_why(void)
{
    return vox_note;
}

static int vox_held(int v, int lo, int hi)
{
    return v < lo ? lo : v > hi ? hi : v;
}

void vox_set_gain(int pct) { vox_g = vox_held(pct, 0, 100); }
void vox_set_anti(int pct) { vox_a = vox_held(pct, 0, 100); }
void vox_set_delay(int d10) { vox_d = vox_held(d10, 0, VOX_DELAY_MAX); }
int vox_gain(void) { return vox_g; }
int vox_anti(void) { return vox_a; }
int vox_delay(void) { return vox_d; }

/* -10 dBFS at 0 %, -50 at 100 %: 255 + 2 dBFS = 235 - 0.8 g */
int vox_threshold(int g)
{
    g = vox_held(g, 0, 100);
    return 235 - (4 * g + 2) / 5;
}

/* -30 dB at 0 %, +10 at 100 %: 2 dB = 0.8 a - 60 */
int vox_anti_offset(int a)
{
    a = vox_held(a, 0, 100);
    return (4 * a + 2) / 5 - 60;
}

static int vox_of(int saved, int max, int dflt)
{
    return saved >= 1 && saved <= max + 1 ? saved - 1 : dflt;
}

int vox_gain_of(int saved) { return vox_of(saved, 100, VOX_GAIN_DEFAULT); }
int vox_anti_of(int saved) { return vox_of(saved, 100, VOX_ANTI_DEFAULT); }
int vox_delay_of(int saved) { return vox_of(saved, VOX_DELAY_MAX, VOX_DELAY_DEFAULT); }
int vox_saved(int value) { return value + 1; }

int vox_next_pct(int pct)
{
    return pct < 0 || pct >= 100 ? 0 : pct / 10 * 10 + 10;
}

int vox_next_delay(int d10)
{
    static const uint8_t steps[] = { 0, 1, 2, 3, 5, 7, 10, 15, 20 };

    for (int i = 0; i < (int)sizeof steps; i++)
        if (d10 >= 0 && steps[i] > d10)
            return steps[i];
    return 0;
}

void vox_levels(int mic, int spk)
{
    vst.mic = mic;
    vst.spk = spk;
    vst.fresh = 1;
}

int vox_poll(uint32_t ms, int keyed)
{
    int fresh = vst.fresh;

    vst.fresh = 0;
    if (fresh)
        vst.age_ms = 0;
    else if (vst.age_ms < VOX_STALE_MS)
        vst.age_ms += ms > VOX_STALE_MS ? VOX_STALE_MS : ms;
    if (!vox_is) {
        vox_quiet();
        return keyed ? VOX_UNKEY : VOX_IDLE;
    }
    if (vst.age_ms >= VOX_STALE_MS || (fresh && vst.mic < 0)) {
        vox_quiet();                        /* no reading (or none to judge): never speech */
        vox_off("no microphone level");
        return keyed ? VOX_UNKEY : VOX_IDLE;
    }
    if (fresh) {
        int t = vox_threshold(vox_g);
        int loud = vst.mic >= t;

        if (loud && vox_a > 0)           /* the speaker's sound in the microphone is not speech */
            loud = vst.mic >= (vst.spk < 0 ? 0 : vst.spk) + vox_anti_offset(vox_a);
        vst.above = !keyed && loud ? vst.above + 1 : 0;
        vst.hold = vst.mic >= t - VOX_HYST;
    }
    if (!keyed) {
        vst.quiet_ms = 0;
        return vst.above >= VOX_ATTACK_N ? VOX_KEY : VOX_IDLE;
    }
    if (vst.hold) {                      /* still speech (or within VOX_HYST of it) */
        vst.quiet_ms = 0;
        return VOX_HOLD;
    }
    vst.quiet_ms += ms;
    if (vst.quiet_ms >= (uint32_t)vox_d * 100u) {
        vox_quiet();
        return VOX_UNKEY;
    }
    return VOX_HOLD;
}
