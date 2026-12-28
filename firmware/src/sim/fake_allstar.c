/* AllStar in the simulator: no Wi-Fi and no protocol library here
 * (app/as_run.c, app/as_node.c). CONNECT is taken with a node number and a
 * password set, the link comes up a second later, someone talks from its
 * third second to its sixth. */
#include "as_run.h"
#include "lib.h"
#include "lvgl.h"

static struct as_cfg cfg;
static int have, on;
static uint32_t to, t0;

void as_run_cfg(const struct as_cfg *c) { cfg = *c; have = 1; }
int as_run_have_cfg(void) { return have; }
void as_run_cfg_get(struct as_cfg *c) { *c = cfg; }

int as_run_connect(uint32_t node)
{
    if (!node || node == cfg.node)
        return AS_RUN_NODE;
    if (!cfg.on || !cfg.node || !cfg.pw[0])
        return AS_RUN_GATE;
    on = 1;
    to = node;
    t0 = lv_tick_get();
    return AS_RUN_OK;
}

void as_run_end(void) { on = 0; }
int as_run_on(void) { return on; }

void as_run_status(struct as_status *s)
{
    static const struct as_live live = { 1 };
    uint32_t t = lv_tick_get() - t0;

    memset(s, 0, sizeof *s);
    s->on = (uint8_t)on;
    s->block = (uint8_t)as_gate(&cfg, &live);
    s->to = to;
    if (!on)
        return;
    s->phase = t < 1000 ? ASP_CALL : ASP_UP;
    if (s->phase == ASP_UP) {
        s->up_s = (t - 1000) / 1000;
        s->heard = t >= 3000 && t < 6000;
        strcpy(s->message, "Welcome to the hub");
    }
}

void as_mic_sample(int16_t s) { (void)s; }
int as_voc_pull(int16_t *pcm, int ahead) { (void)pcm, (void)ahead; return 0; }
int cmd_allstar(int argc, char **argv) { (void)argc, (void)argv; return 0; }
