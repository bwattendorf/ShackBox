/* The transmit microphone equalizer: see mic_eq.h. */
#include "mic_eq.h"
#include "shackbox_eq.h"
#include <string.h>

/* the designed curve and its filter state (read by the voc task) */
static struct sbx_eq eq;
/* 1 when eq holds a real non-Flat curve the voc task may run */
static volatile int on;
/* the preset the operator chose (shown on the page) */
static int preset_sel;

/* the choice waiting for the voc task to build */
static volatile int pending;
static int preset_req;
static int16_t gains_req[MIC_EQ_BANDS];

/* the neutral names (no product name) */
static const char *const names[MIC_EQ_PRESETS] = {
    "Flat", "Presence", "Warm", "Custom",
};

/* the library preset behind each neutral name (the library's own names
 * never reach the screen) */
static const int lib_preset[MIC_EQ_PRESETS] = {
    SBX_EQ_FLAT, SBX_EQ_K9EID, SBX_EQ_RAGCHEW, SBX_EQ_USER,
};

const char *mic_eq_name(int preset)
{
    return preset >= 0 && preset < MIC_EQ_PRESETS ? names[preset] : names[MIC_EQ_FLAT];
}

int mic_eq_preset(void)
{
    return preset_sel;
}

void mic_eq_set(int preset, const int16_t *gains)
{
    int16_t g[MIC_EQ_BANDS] = { 0 };

    if (preset < 0 || preset >= MIC_EQ_PRESETS)
        preset = MIC_EQ_FLAT;
    if (gains)
        memcpy(g, gains, sizeof g);
    preset_sel = preset;
    memcpy(gains_req, g, sizeof gains_req);
    preset_req = preset;
    __asm__ volatile("" ::: "memory");  /* the request before the flag */
    pending = 1;
}

/* the voc task: build the curve the operator chose (the design uses
 * floating point, allowed on this task) */
static void build(void)
{
    int p;
    int16_t g[MIC_EQ_BANDS];

    pending = 0;                        /* first: a choice made while we read is built at the next call */
    __asm__ volatile("" ::: "memory");
    p = preset_req;
    memcpy(g, gains_req, sizeof g);
    __asm__ volatile("" ::: "memory");
    on = 0;                             /* mic_eq_run passes the input while we build */
    __asm__ volatile("" ::: "memory");
    if (p == MIC_EQ_FLAT) {
        memset(&eq, 0, sizeof eq);      /* n = 0 */
        return;
    }
    if (sbx_eq_design_mic(lib_preset[p], MIC_EQ_RATE, g, &eq) != 0 || eq.n <= 0) {
        memset(&eq, 0, sizeof eq);      /* a curve we could not build: stay off */
        return;
    }
    __asm__ volatile("" ::: "memory");  /* the curve before it is used */
    on = 1;
}

void mic_eq_poll(void)
{
    if (pending)
        build();
}

void mic_eq_run(int16_t *buf, int n)
{
    if (pending)
        build();
    if (!on || n <= 0 || !buf)
        return;
    /* integer biquads in place; sbx_eq_run leaves the samples as they
     * were if the struct is not a curve it filled */
    sbx_eq_run(&eq, buf, n);
}

void mic_eq_reset(void)
{
    sbx_eq_reset(&eq);
}

int mic_eq_sections(void)
{
    return on ? eq.n : 0;
}
