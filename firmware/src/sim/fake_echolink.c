/* EchoLink in the simulator: no Wi-Fi and no protocol library here
 * (app/el_run.c, app/el_node.c). FIND gives made-up stations a second later;
 * a touch on one connects in a second, someone talks from its third second
 * to its sixth. */
#include "el_run.h"
#include "lib.h"
#include "lvgl.h"
#include "net_audio.h"
#include "settings.h"

static struct el_cfg cfg;
static int have, on, looked;
static char to[EL_CALL];
static uint32_t t0, f0;

static const struct sbx_el_entry made_up[] = {
    { 0x0A000001, 9999, "*ECHOTEST*", "Conference Server", 1, 2, { 0 } },
    { 0x0A000002, 123456, "Q1DEMO-R", "Sample City 146.52", 0, 2, { 0 } },
    { 0x0A000003, 234567, "Q1DEMO-L", "Sample City link", 1, 2, { 0 } },
    { 0x0A000004, 345678, "Q0TST", "Anytown", 0, 3, { 0 } },
    { 0x0A000005, 456789, "*Q1DEMO*", "A demo conference [3/200]", 1, 3, { 0 } },
};

void el_run_cfg(const struct el_cfg *c) { cfg = *c; have = 1; }
int el_run_have_cfg(void) { return have; }
void el_run_cfg_get(struct el_cfg *c) { *c = cfg; }

static enum el_block gate(void)
{
    struct settings s;

    settings_get(&s);
    return el_gate(&cfg, s.ft8_call, 1);
}

int el_run_search(const char *what)
{
    if (gate())
        return EL_RUN_GATE;
    format(to, sizeof to, "%s", what);
    looked = 1;
    f0 = lv_tick_get();
    return EL_RUN_OK;
}

int el_run_connect(const char *call)
{
    if (gate())
        return EL_RUN_GATE;
    if (!el_call(call, to))
        return EL_RUN_CALL;
    on = 1;
    looked = 0;
    t0 = lv_tick_get();
    return EL_RUN_OK;
}

void el_run_end(void) { on = 0; }
int el_run_on(void) { return on; }

void el_run_status(struct el_status *s)
{
    uint32_t t = lv_tick_get() - t0;

    memset(s, 0, sizeof *s);
    s->on = (uint8_t)on;
    s->block = (uint8_t)gate();
    format(s->what, sizeof s->what, "%s", to);
    if (looked) {
        s->phase = lv_tick_get() - f0 < 1000 ? ELP_LIST : ELP_IDLE;
        s->end = s->phase ? ELE_NONE : ELE_LISTED;
        s->finds = s->phase == ELP_IDLE;
    }
    if (!on)
        return;
    s->phase = t < 1000 ? ELP_CALL : ELP_UP;
    if (s->phase == ELP_UP) {
        s->up_s = (t - 1000) / 1000;
        s->hearing = t >= 3000 && t < 6000;
        strcpy(s->who, to);
        strcpy(s->name, "Conference");
        strcpy(s->text, "EchoLink audio test\nTalk, then let go: it plays\nyour voice back.\n\n->Q1DEMO-R Sample City\nQ0TST Anytown");
    }
}

int el_run_found(struct sbx_el_entry *e, int cap)
{
    int n = (int)(sizeof made_up / sizeof made_up[0]);

    if (!looked || lv_tick_get() - f0 < 1000)
        return 0;
    if (n > cap)
        n = cap;
    memcpy(e, made_up, (size_t)n * sizeof *e);
    return n;
}

int cmd_echolink(int argc, char **argv) { (void)argc, (void)argv; return 0; }

/* net_audio.c is not here: no microphone or loudspeaker to lend */
enum na_owner na_owner(void) { return on ? NA_ECHOLINK : NA_NONE; }
int na_voc_pull(int16_t *out, int queued) { (void)out, (void)queued; return 0; }
