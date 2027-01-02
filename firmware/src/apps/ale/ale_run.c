/* ALE.BIN's work: see ale_run.h */
#include <string.h>
#include "ale_run.h"
#include "shackbox_ale.h"

#define ALE_RATE 12000                  /* the kit's feed, after rx_feed's 16->12 kHz */

const uint32_t ale_chan_hz[ALE_CHANS] = { 3596000, 7102000, 10145500, 14109000, 18106000, 21096000, 24926000, 28146000 };

int ale_chan_next(int at, uint32_t skip)
{
    for (int k = 1; k < ALE_CHANS; k++)
        if (!(skip >> (at + k) % ALE_CHANS & 1))
            return (at + k) % ALE_CHANS;
    return at;
}

#define KNOWN 16                        /* the library's list (crates/ale HEARD_MAX) */
static struct {
    char call[ALE_CALL];
    uint16_t count;
    uint32_t hz;
} known[KNOWN];                         /* where each was heard last */
static int known_next;
static volatile uint32_t dial;

static int started;                     /* the work area is lent and the receiver is up */

int ale_run_start(void *work, uint32_t len)
{
    if (!work || len < sbx_ale_work_size())
        return -1;
    if (sbx_ale_work_init(work, len))
        return -1;
    if (sbx_ale_rx_init(ALE_RATE)) {
        sbx_ale_work_done();
        return -1;
    }
    started = 1;
    return 0;
}

void ale_run_stop(void)
{
    if (started) {
        sbx_ale_work_done();
        started = 0;
    }
}

void ale_run_reset(void)
{
    memset(known, 0, sizeof known);
    if (started)
        sbx_ale_rx_init(ALE_RATE);      /* forgets the heard list and the counts */
}

void ale_run_audio(const int16_t *x, int n)
{
    if (started && x && n > 0)
        sbx_ale_rx_push(x, n);
}

const char *ale_run_type(int kind)
{
    switch (kind) {
    case SBX_ALE_TO:   return "TO";
    case SBX_ALE_TIS:  return "TIS";
    case SBX_ALE_TWAS: return "TWAS";
    case SBX_ALE_FROM: return "FROM";
    case SBX_ALE_DATA: return "DATA";
    case SBX_ALE_THRU: return "THRU";
    case SBX_ALE_CMD:  return "CMD";
    case SBX_ALE_REP:  return "REP";
    default:           return "?";
    }
}

void ale_run_dial(uint32_t hz)
{
    dial = hz;
}

/* the dial when @call was heard for the @count-th time */
static uint32_t heard_on(const char *call, uint16_t count)
{
    int k;

    for (k = 0; k < KNOWN; k++)
        if (!strcmp(known[k].call, call))
            break;
    if (k == KNOWN) {
        k = known_next;
        known_next = (known_next + 1) % KNOWN;
        memset(&known[k], 0, sizeof known[k]);
        memcpy(known[k].call, call, strlen(call) + 1);
    }
    if (known[k].count != count) {
        known[k].count = count;
        known[k].hz = dial;
    }
    return known[k].hz;
}

/* insert @line into @v, keeping it sorted by last_seconds (freshest first)
 * and at most ALE_HEARD long */
static void insert(struct ale_view *v, const struct ale_heard_line *line)
{
    int i, pos = v->n_heard;

    for (i = 0; i < v->n_heard; i++)
        if (line->last_seconds > v->heard[i].last_seconds) {
            pos = i;
            break;
        }
    if (pos >= ALE_HEARD)
        return;                         /* older than every one already kept */
    if (v->n_heard < ALE_HEARD)
        v->n_heard++;
    for (i = v->n_heard - 1; i > pos; i--)
        v->heard[i] = v->heard[i - 1];
    v->heard[pos] = *line;
}

void ale_run_view(struct ale_view *v)
{
    int n, i;
    char chars[3];

    memset(v, 0, sizeof *v);
    v->last_kind = -1;
    if (!started)
        return;
    v->words = sbx_ale_words();
    v->soundings = sbx_ale_soundings();
    v->sections = sbx_ale_sections();
    v->seconds = sbx_ale_seconds();
    if (sbx_ale_last_word(&v->last_kind, chars)) {
        v->last_chars[0] = chars[0];
        v->last_chars[1] = chars[1];
        v->last_chars[2] = chars[2];
        v->last_chars[3] = 0;
    }
    n = sbx_ale_heard_count();
    for (i = 0; i < n; i++) {
        struct sbx_ale_heard h;
        struct ale_heard_line line;

        memset(&line, 0, sizeof line);
        if (!sbx_ale_heard_get(i, &h, line.call, ALE_CALL))
            continue;
        line.kind = h.kind;
        line.sounding = h.sounding;
        line.quality = h.quality;
        line.count = h.count;
        line.last_seconds = h.last_seconds;
        line.hz = heard_on(line.call, h.count);
        insert(v, &line);
    }
}
