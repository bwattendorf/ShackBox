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

/* the logbook time rule for a card app (kit_launch.h, docs/LOGGING_DESIGN.md):
 * each kit_out_qso record whose UTC was not known at the press carries a
 * fixed <APP_SBX_AGE:6> field, filled at the hand-back with the record's
 * age in seconds so ShackBox stamps it with (its UTC now) minus the age. */
#define KIT_QSO_PEND 32                 /* most such records in one session */
#define AGE_OFF 52u                     /* the 6 age digits' offset in the record */
static struct { uint32_t press_ms; uint16_t off; } qso_pend[KIT_QSO_PEND];
static int qso_n_pend;
static int qso_saved;                   /* contacts logged this session (kit_log_count) */
static int (*utc_src)(uint32_t *date, uint32_t *time);  /* a real UTC, or NULL */

static uint32_t qso_ms(void)
{
    return (uint32_t)xTaskGetTickCount() * portTICK_PERIOD_MS;
}

void kit_launch_take(void)
{
    struct handover h;
    int r = LAUNCH_NONE;

    launch_in_init(&in);
    seq = handover_peek(HANDOVER, &h) ? handover_seq(&h) : 0;
    if (seq)
        r = launch_in_get(LAUNCH_IN(LAUNCH_BLOCK), seq, &in);
    launch_clear(LAUNCH_IN(LAUNCH_BLOCK));
    qso_n_pend = 0;
    qso_saved = 0;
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

/* the LT_LOG record @adif (@n bytes), with the age slot at inner offset
 * @age_inner (<0 when the UTC is already stamped): added and, for the age
 * case, the press tick and the slot's place in the block kept for finalize */
static int qso_add(const char *adif, int n, int age_inner)
{
    int r;
    unsigned used_before;

    if (!seq || !launch_adif_ok(adif, (unsigned)n))
        return -1;
    taskENTER_CRITICAL();               /* two tasks at once: one after the other */
    used_before = out.used;
    r = launch_out_add(&out, seq, LT_LOG, adif, (unsigned)n);
    if (!r) {
        qso_saved++;
        if (age_inner >= 0 && qso_n_pend < KIT_QSO_PEND) {
            qso_pend[qso_n_pend].press_ms = qso_ms();
            qso_pend[qso_n_pend].off = (uint16_t)(LAUNCH_HEAD + used_before + 2 + (unsigned)age_inner);
            qso_n_pend++;
        }
    }
    taskEXIT_CRITICAL();
    return r;
}

int kit_log_count(void)
{
    return qso_saved;
}

int kit_log_full(void)
{
    return out.full;
}

int kit_out_qso(const char *call, const char *grid, const char *mode, const char *submode,
                const char *rst_sent, const char *rst_rcvd)
{
    struct kit_rx rx;
    char adif[LAUNCH_LOG_MAX + 1], freq[20];
    int n = 0, cap = (int)sizeof adif, age_inner = -1;
    uint32_t date = 0, time = 0;

    if (!call || !call[0] || !mode || !mode[0])
        return -1;
    kit_rx_get(0, &rx);
    /* QSO_DATE/TIME_ON first, at a fixed offset. A real UTC (utc_src) is
     * written straight in; otherwise the placeholder, an <APP_SBX_AGE:6>
     * slot kit_launch_finalize fills, and the pending note. Fixed lengths
     * and offset so the slots are in-place overwrites. */
    if (utc_src && utc_src(&date, &time) && date)
        n += format(adif + n, cap - n, "<QSO_DATE:8>%08lu<TIME_ON:6>%06lu",
                    (unsigned long)date, (unsigned long)time);
    else {
        n += format(adif + n, cap - n, "<QSO_DATE:8>00000000<TIME_ON:6>000000<APP_SBX_AGE:6>000000");
        age_inner = (int)AGE_OFF;
    }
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
    return qso_add(adif, n, age_inner);
}

void kit_launch_set_utc_src(int (*fn)(uint32_t *date, uint32_t *time))
{
    utc_src = fn;
}

void kit_launch_finalize(void)
{
    uint32_t now, age;
    char d[7];
    int i;

    if (!seq || !qso_n_pend)
        return;
    now = qso_ms();
    taskENTER_CRITICAL();
    for (i = 0; i < qso_n_pend; i++) {
        age = (now - qso_pend[i].press_ms) / 1000u;
        if (age > 999999u)
            age = 999999u;
        format(d, sizeof d, "%06lu", (unsigned long)age);
        memcpy(out.half + qso_pend[i].off, d, 6);
    }
    launch_w_seal(&out, LAUNCH_OUT_MAGIC, seq);
    qso_n_pend = 0;
    taskEXIT_CRITICAL();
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
