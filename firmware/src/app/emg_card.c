/* MENU > FIELD > EMERGENCY's card side: see emg_card.h. Never transmits. */
#undef LOG_TAG
#define LOG_TAG "emerg"
#include "FreeRTOS.h"
#include "task.h"
#include "emg_card.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "recfile.h"
#include "remote.h"
#include "sd_paths.h"

#define DATE 0x5D91                     /* 2026-12-17: a file's date without the GPS's */
#define BARRIER() __asm__ volatile("" ::: "memory")

static struct emg_mem *volatile blk;
static volatile int state = EMG_F_IDLE;

/* ------------------------------------------------------------ the GUI task */

struct emg_mem *emg_card_open(int *wait)
{
    struct emg_mem *m;

    *wait = state != EMG_F_IDLE;
    if (*wait)
        return 0;
    if (!(m = page_mem_take(sizeof *m, "emergency")))
        return 0;
    memset(m, 0, sizeof *m);
    blk = m;
    BARRIER();
    state = EMG_F_LOADING;
    return m;
}

int emg_card_state(void)
{
    int s = state;

    BARRIER();
    return s;
}

int emg_card_record(struct emg_mem *m, const char *text, int text_n, const char *adif, int adif_n)
{
    int ok;

    if (!m || text_n < 0 || adif_n < 0)
        return -1;
    taskENTER_CRITICAL();
    ok = m->q_text_n + (uint32_t)text_n <= EMG_Q_TEXT && m->q_adif_n + (uint32_t)adif_n <= EMG_Q_ADIF;
    if (ok) {
        memcpy(m->q_text + m->q_text_n, text, (unsigned)text_n);
        m->q_text_n += (uint32_t)text_n;
        memcpy(m->q_adif + m->q_adif_n, adif, (unsigned)adif_n);
        m->q_adif_n += (uint32_t)adif_n;
        m->q_recs++;
    } else {
        m->lost++;
    }
    taskEXIT_CRITICAL();
    return ok ? 0 : -1;
}

void emg_card_counts(struct emg_mem *m, uint32_t *written, uint32_t *lost, int *error)
{
    taskENTER_CRITICAL();
    *written = m->written;
    *lost = m->lost;
    *error = m->error;
    taskEXIT_CRITICAL();
}

void emg_card_close(struct emg_mem *m)
{
    if (!m || m != blk)
        return;
    BARRIER();
    taskENTER_CRITICAL();
    state = EMG_F_CLOSING;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the remote task */

static uint32_t dir_now(void)
{
    if (!ic705_dir && card_open())
        return 0;
    return ic705_dir;
}

/* file @name, at most @room bytes, into @to: 0 and *@n, or EMG_E_* */
static int load(const char *name, uint8_t *to, uint32_t room, uint32_t *n)
{
    uint32_t dir, cluster, size;
    int r;

    *n = 0;
    if (!(dir = dir_now()))
        return EMG_E_NO_CARD;
    if (fat_find_in(dir, name, 0, &cluster, &size))
        return EMG_E_NO_FILE;
    if (size > room)
        return EMG_E_TOO_BIG;
    if (size && (r = fat_load(cluster, size, to, room))) {
        LOGW("%s: %s", name, error_name(r));
        return EMG_E_CARD;
    }
    *n = size;
    return 0;
}

/* the GPS's date and time for the files, else the fixed date */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = DATE;
        *time = 0;
    }
}

/* what is queued to the card */
static void flush(struct emg_mem *m)
{
    uint32_t dir = 0, cl, size, nt, na, recs;
    uint16_t date, time;
    int r = 0;

    taskENTER_CRITICAL();
    nt = m->q_text_n;
    na = m->q_adif_n;
    recs = m->q_recs;
    taskEXIT_CRITICAL();
    if (!recs)
        return;
    stamp(&date, &time);
    if (!(dir = dir_now()))
        r = E_NOCARD;
    /* the text lines: copied out, the queue's part taken */
    if (!r) {
        taskENTER_CRITICAL();
        memcpy(m->w, m->q_text, (unsigned)nt);
        taskEXIT_CRITICAL();
        r = fat_done(fat_append(dir, EMG_LOG_FILE, (const uint8_t *)m->w, nt, date, time));
    }
    /* the ADIF: a new file gets the header first */
    if (!r && fat_find_in(dir, EMG_ADIF_FILE, 0, &cl, &size) == E_NOFILE)
        r = fat_done(fat_append(dir, EMG_ADIF_FILE, (const uint8_t *)m->adif_head,
                                (uint32_t)strlen(m->adif_head), date, time));
    if (!r) {
        taskENTER_CRITICAL();
        memcpy(m->w, m->q_adif, (unsigned)na);
        taskEXIT_CRITICAL();
        r = fat_done(fat_append(dir, EMG_ADIF_FILE, (const uint8_t *)m->w, na, date, time));
    }
    if (r)
        LOGW("%s: %u records not written: %s", EMG_LOG_FILE, (unsigned)recs, error_name(r));
    /* what was written (or refused) out of the queues; more may have come */
    taskENTER_CRITICAL();
    memmove(m->q_text, m->q_text + nt, (unsigned)(m->q_text_n - nt));
    m->q_text_n -= nt;
    memmove(m->q_adif, m->q_adif + na, (unsigned)(m->q_adif_n - na));
    m->q_adif_n -= na;
    m->q_recs -= recs;
    if (r)
        m->lost += recs;
    else
        m->written += recs;
    m->error = r;
    taskEXIT_CRITICAL();
}

void emg_card_poll(void)
{
    struct emg_mem *m = blk;
    int s = state;

    BARRIER();
    if (!m)
        return;
    if (s == EMG_F_LOADING) {
        m->nets_r = load(EMG_NETS_FILE, m->nets, EMG_NETS_MAX, &m->nets_n);
        m->batt_r = load(EMG_BATT_FILE, m->batt, EMG_BATT_MAX, &m->batt_n);
        LOGI("%s: %u bytes (%d), %s: %u bytes (%d)", EMG_NETS_FILE, (unsigned)m->nets_n, m->nets_r,
             EMG_BATT_FILE, (unsigned)m->batt_n, m->batt_r);
        BARRIER();
        taskENTER_CRITICAL();           /* closed meanwhile: CLOSING stands */
        if (state == EMG_F_LOADING)
            state = EMG_F_LOADED;
        taskEXIT_CRITICAL();
    } else if (s == EMG_F_LOADED) {
        flush(m);
    } else if (s == EMG_F_CLOSING) {
        flush(m);
        if (m->lost)
            LOGW("%s: %u records written, %u lost", EMG_LOG_FILE, (unsigned)m->written, (unsigned)m->lost);
        blk = 0;
        vPortFree(m);
        BARRIER();
        state = EMG_F_IDLE;
    }
}
