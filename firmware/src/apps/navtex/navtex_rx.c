/* NAVTEX's messages: see navtex_rx.h */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "navtex_rx.h"
#include "recfile.h"
#include "remote.h"
#include "sd_paths.h"

#undef LOG_TAG
#define LOG_TAG "navtex"
#define DATE    0x5B87                  /* 2025-12-07: a file's date without the GPS's (as rec.c) */
#define FILE_BYTES (NAVTEX_TEXT + NAVTEX_TEXT / 16 + 256)   /* the text, CR LF, the head and tail */

/* all under the critical section: the dig task adds, the gui task reads,
 * the remote task saves */
static struct navtex_list list;
static struct navtex_rx_status st = { .autosave = 1 };
static uint32_t ask_id;                 /* SAVE: the message asked, 0 none */
static uint32_t file_buf[FILE_BYTES / 4];   /* the remote task's: a file as written */

/* the GPS's date and time if it has them; 0 0 if not */
static void stamp(uint16_t *date, uint16_t *time)
{
    if (gps.time_ok && gps.year >= 2020 && gps.year < 2100) {
        *date = rec_fat_date(gps.year, gps.month, gps.day);
        *time = rec_fat_time(gps.hh, gps.mm, gps.ss);
    } else {
        *date = 0;
        *time = 0;
    }
}

void navtex_rx_heard(const struct sbx_navtex_msg *m, const char *text, uint32_t hz)
{
    uint16_t date, time;

    if (m->repeat) {
        taskENTER_CRITICAL();
        st.repeats++;
        taskEXIT_CRITICAL();
        LOGI("%c%c%02u again: not kept", m->station, m->subject, (unsigned)m->serial);
        return;
    }
    stamp(&date, &time);
    taskENTER_CRITICAL();
    navtex_list_add(&list, (char)m->station, (char)m->subject, m->serial, m->complete, m->errors,
                    text, m->len, hz, date, time);
    if (m->truncated)
        list.e[list.n - 1].cut = 1;
    st.n = list.n;
    st.seq++;
    taskEXIT_CRITICAL();
    LOGI("%c%c%02u: %u characters, %u lost%s", m->station, m->subject, (unsigned)m->serial,
         (unsigned)m->len, (unsigned)m->errors, m->complete ? "" : ", cut short");
}

void navtex_rx_status(struct navtex_rx_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    s->busy = ask_id != 0;
    if (st.autosave)
        for (int i = 0; i < list.n; i++)
            if (!list.e[i].saved)
                s->busy = 1;
    taskEXIT_CRITICAL();
}

int navtex_rx_get(int i, struct navtex_entry *e, char *text, int cap)
{
    int n;

    taskENTER_CRITICAL();
    if (i < 0 || i >= list.n) {
        taskEXIT_CRITICAL();
        return -1;
    }
    *e = list.e[i];
    if (text && cap > 0) {
        n = e->len < cap - 1 ? e->len : cap - 1;
        memcpy(text, navtex_list_text(&list, i), (unsigned)n);
        text[n] = 0;
    }
    taskEXIT_CRITICAL();
    return 0;
}

int navtex_rx_shown(uint32_t stations, uint32_t subjects, int *out)
{
    int n;

    taskENTER_CRITICAL();
    n = navtex_list_shown(&list, stations, subjects, out);
    taskEXIT_CRITICAL();
    return n;
}

void navtex_rx_save(uint32_t id)
{
    taskENTER_CRITICAL();
    ask_id = id;
    taskEXIT_CRITICAL();
}

void navtex_rx_autosave(int on)
{
    taskENTER_CRITICAL();
    st.autosave = on != 0;
    /* turned on: only what comes from now, not the list kept so far */
    for (int i = 0; on && i < list.n; i++)
        list.e[i].saved |= 2;
    st.seq++;
    taskEXIT_CRITICAL();
}

void navtex_rx_clear(void)
{
    taskENTER_CRITICAL();
    navtex_list_clear(&list);
    st.n = 0;
    st.seq++;
    taskEXIT_CRITICAL();
}

static void note(int error, const char *fmt, ...) __attribute__((format(printf, 2, 3)));
static void note(int error, const char *fmt, ...)
{
    char t[sizeof st.note];
    va_list ap;

    va_start(ap, fmt);
    vformat(t, sizeof t, fmt, ap);
    va_end(ap);
    if (error)
        LOGW("%s (%s)", t, error_name(error));
    else
        LOGI("%s", t);
    taskENTER_CRITICAL();
    memcpy(st.note, t, sizeof t);
    st.error = error;
    st.seq++;
    taskEXIT_CRITICAL();
}

/* the next message to save: the one asked, else (AUTO SAVE) the oldest
 * not yet saved; its id, 0 none */
static uint32_t next_job(int *asked)
{
    uint32_t id = 0;

    taskENTER_CRITICAL();
    *asked = 0;
    if (ask_id) {
        id = ask_id;
        ask_id = 0;
        *asked = 1;
    } else if (st.autosave) {
        for (int i = 0; i < list.n && !id; i++)
            if (!list.e[i].saved)
                id = list.e[i].id;
    }
    taskEXIT_CRITICAL();
    return id;
}

/* message @id onto the card; 0 or an E_ code */
static int save(uint32_t id, int asked)
{
    struct navtex_entry e;
    uint32_t dir, at, cluster, size;
    uint16_t date, time;
    char name[13];
    int i, len, r;

    taskENTER_CRITICAL();
    i = navtex_list_find(&list, id);
    if (i < 0) {
        taskEXIT_CRITICAL();
        return 0;                       /* dropped meanwhile */
    }
    e = list.e[i];
    len = navtex_file_text((char *)file_buf, sizeof file_buf, &e, navtex_list_text(&list, i));
    taskEXIT_CRITICAL();
    if (e.saved & 1) {
        if (asked)
            note(0, "Saved already, as %s", e.name);
        return 0;
    }
    date = e.date ? e.date : DATE;
    time = e.date ? e.time : 0;
    if ((r = sdp_write_dir(SDP_NAVTEX, date, time, &dir))) {    /* \SHACKBOX\NAVTEX, else \IC-705\NAVTEX */
        char where[24];

        sdp_path(SDP_NAVTEX, SDP_AT_WRITE, where, sizeof where);
        note(r, "%s not made", where);
        return r;
    }
    for (int k = 0;; k++) {
        if (navtex_file_name(name, e.station, e.subject, e.serial, k)) {
            note(E_DIRFULL, "No names left for %c%c%02u", e.station, e.subject, (unsigned)e.serial);
            return E_DIRFULL;
        }
        if (sdp_find(SDP_NAVTEX, name, &at, &cluster, &size))
            break;                      /* in neither folder: this name */
    }
    r = fat_done(fat_write(dir, name, (const uint8_t *)file_buf, (uint32_t)len, date, time));
    if (r) {
        note(r, r == E_DIRFULL ? "The NAVTEX folder is full" : "%s not written", name);
        return r;
    }
    taskENTER_CRITICAL();
    i = navtex_list_find(&list, id);
    if (i >= 0) {
        list.e[i].saved = 1;
        memcpy(list.e[i].name, name, sizeof name);
    }
    taskEXIT_CRITICAL();
    note(0, "Saved %s", name);
    return 0;
}

void navtex_rx_poll(void)
{
    uint32_t id;
    int asked;

    while ((id = next_job(&asked)) != 0) {
        if (!ic705_dir) {
            int i;

            note(E_NOCARD, "No card: not saved");
            taskENTER_CRITICAL();       /* AUTO SAVE: not tried again and again */
            i = navtex_list_find(&list, id);
            if (i >= 0 && !asked)
                list.e[i].saved |= 2;
            taskEXIT_CRITICAL();
            continue;
        }
        if (save(id, asked) && !asked) {
            int i;

            taskENTER_CRITICAL();       /* a card error: this one not tried again by itself */
            i = navtex_list_find(&list, id);
            if (i >= 0)
                list.e[i].saved |= 2;
            taskEXIT_CRITICAL();
        }
    }
}
