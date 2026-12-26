/* The app's side of the launch block: see kit_launch.h */
#define LOG_TAG "app"
#include "FreeRTOS.h"
#include "task.h"
#include "handover.h"
#include "kit_launch.h"
#include "kit_radio.h"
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

/* "<NAME:len>value" appended at @n; @cap signals overflow (n stays >= cap) */
static int fld(char *b, int cap, int n, const char *name, const char *val)
{
    if (n >= cap)
        return cap;
    return n + format(b + n, cap - n, "<%s:%u>%s", name, (unsigned)strlen(val), val);
}

int kit_out_qso(const char *call, const char *grid, const char *mode, const char *submode,
                const char *rst_sent, const char *rst_rcvd)
{
    struct kit_rx rx;
    char adif[LAUNCH_LOG_MAX + 1], freq[20];
    int n = 0, cap = (int)sizeof adif;

    if (!call || !call[0] || !mode || !mode[0])
        return -1;
    kit_rx_get(0, &rx);
    /* QSO_DATE/TIME_ON first, at a fixed offset, as a placeholder ShackBox
     * stamps when it saves (apps.c): a card app has no clock the logbook
     * trusts. Fixed lengths and offset, so the stamp is an in-place
     * overwrite. */
    n += format(adif + n, cap - n, "<QSO_DATE:8>00000000<TIME_ON:6>000000");
    n = fld(adif, cap, n, "CALL", call);
    n = fld(adif, cap, n, "MODE", mode);
    if (submode && submode[0])
        n = fld(adif, cap, n, "SUBMODE", submode);
    if (rx.hz) {                        /* ADIF FREQ is MHz */
        format(freq, sizeof freq, "%lu.%06lu", (unsigned long)(rx.hz / 1000000),
               (unsigned long)(rx.hz % 1000000));
        n = fld(adif, cap, n, "FREQ", freq);
    }
    if (rst_sent && rst_sent[0])
        n = fld(adif, cap, n, "RST_SENT", rst_sent);
    if (rst_rcvd && rst_rcvd[0])
        n = fld(adif, cap, n, "RST_RCVD", rst_rcvd);
    if (grid && grid[0])
        n = fld(adif, cap, n, "GRIDSQUARE", grid);
    if (n < cap)
        n += format(adif + n, cap - n, "<EOR>");
    if (n <= 0 || n >= cap)             /* overflowed: nothing sent */
        return -1;
    return kit_out_log(adif);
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
