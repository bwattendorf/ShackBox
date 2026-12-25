/* The app's side of the launch block: see kit_launch.h */
#define LOG_TAG "app"
#include "FreeRTOS.h"
#include "task.h"
#include "handover.h"
#include "kit_launch.h"
#include "lib.h"
#include "log.h"

static struct launch_in in;
static struct launch_w out;
static uint32_t seq;                    /* this start's; 0: nothing to answer */

void kit_launch_take(void)
{
    struct handover h;
    int r = LAUNCH_NONE;

    launch_in_init(&in);
    seq = handover_peek(HANDOVER, &h) ? handover_seq(&h) : 0;
    if (seq)
        r = launch_in_get(LAUNCH_IN(LAUNCH_BLOCK), seq, &in);
    launch_clear(LAUNCH_IN(LAUNCH_BLOCK));
    if (seq)
        launch_out_begin(&out, LAUNCH_OUT(LAUNCH_BLOCK), seq);
    LOGI("the launch block: %s, %d arguments%s", launch_why(r), in.n_args, in.has_tune ? ", a frequency" : "");
}

const struct launch_in *kit_launch(void)
{
    return &in;
}

const char *kit_launch_arg(const char *key)
{
    return launch_in_arg(&in, key);
}

static int add(int tag, const void *d, unsigned n)
{
    int r;

    if (!seq)
        return -1;
    taskENTER_CRITICAL();               /* two tasks at once: one after the other */
    r = launch_out_add(&out, seq, tag, d, n);
    taskEXIT_CRITICAL();
    return r;
}

int kit_out_msg(const char *t)
{
    return add(LT_MSG, t, strlen(t));
}

int kit_out_log(const char *adif)
{
    unsigned n = strlen(adif);

    return launch_adif_ok(adif, n) ? add(LT_LOG, adif, n) : -1;
}

int kit_out_tuned(int rx, uint32_t hz, int mode)
{
    struct launch_tune t = { (uint8_t)rx, hz, (uint8_t)(mode + 1) };
    uint8_t b[LAUNCH_TUNE_LEN];

    if (rx < 0 || rx > 255 || !hz || mode < -1 || mode > 254)
        return -1;
    launch_tune_put(b, &t);
    return add(LT_TUNED, b, sizeof b);
}
