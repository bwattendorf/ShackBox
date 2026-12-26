/* The card owner's side of the needed flags (app/needed_card.c) over a fake
 * card: a made-up BOOK\LOG.ADI with a re-logged contact and a deleted one is
 * rebuilt into the store (newest revision wins, a deletion counts for
 * nothing), BOOK\NEEDED.BIN is written and then loaded, and a store built
 * for an older log is refused as stale and rebuilt. Needs the library
 * (SBX_MODES_HOST_LIB); without it the test says so and does not run. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "host.h"

#ifndef NEEDED_NO_LIB

void *pvPortMalloc(unsigned long n) { return malloc(n); }
void vPortFree(void *p) { free(p); }

/* ---- a tiny fake card: two files in RAM ---- */
#define F_LOG 1
#define F_NEEDED 2
static uint8_t f_log[8192];
static uint32_t f_log_len;
static uint8_t f_needed[65536];
static uint32_t f_needed_len; /* 0 = no NEEDED.BIN yet */
static uint32_t g_next_id;
static int g_marks_on;        /* the "Needed marks" setting the card owner reads */

/* sd_paths / fat stubs the module calls */
int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cl, uint32_t *size);
int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir);
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room);
int fat_write(uint32_t dir, const char *name, const uint8_t *data, uint32_t size,
              uint16_t date, uint16_t time);
#include "qso_log.h"
void qso_log_status(struct qso_log_status *s) { memset(s, 0, sizeof *s); s->next_id = g_next_id; }

int sdp_find(int k, const char *name, uint32_t *dir, uint32_t *cl, uint32_t *size)
{
    (void)k;
    *dir = 0;
    if (strcmp(name, "LOG.ADI") == 0) {
        *cl = F_LOG;
        *size = f_log_len;
        return 0;
    }
    if (strcmp(name, "NEEDED.BIN") == 0) {
        if (!f_needed_len)
            return 1; /* not found */
        *cl = F_NEEDED;
        *size = f_needed_len;
        return 0;
    }
    return 1;
}
int sdp_write_dir(int k, uint16_t date, uint16_t time, uint32_t *dir)
{
    (void)k; (void)date; (void)time;
    *dir = 0;
    return 0;
}
int fat_load(uint32_t cluster, uint32_t size, uint8_t *dest, uint32_t room)
{
    const uint8_t *src = cluster == F_LOG ? f_log : f_needed;
    if (size > room)
        return -1;
    memcpy(dest, src, size);
    return 0;
}
int fat_write(uint32_t dir, const char *name, const uint8_t *data, uint32_t size,
              uint16_t date, uint16_t time)
{
    (void)dir; (void)date; (void)time;
    if (strcmp(name, "NEEDED.BIN") == 0 && size <= sizeof f_needed) {
        memcpy(f_needed, data, size);
        f_needed_len = size;
        return 0;
    }
    return -1;
}

#include "../app/needed.c"
#include "../app/needed_card.c"
void log_write(enum log_level level, const char *tag, const char *fmt, ...)
{ (void)level; (void)tag; (void)fmt; }
/* the card owner reads the "Needed marks" switch and the clock */
void settings_get(struct settings *s) { memset(s, 0, sizeof *s); s->needed_marks = g_marks_on ? 0x5A : 0; }
int qso_time_now(uint32_t *date, uint32_t *time, char *src)
{ if (date) *date = 20250601; if (time) *time = 120000; if (src) src[0] = 0; return 1; }

/* turn the setting on/off and let the card owner act, as a radio does */
static void marks(int on)
{
    g_marks_on = on;
    needed_card_recheck();
    needed_card_poll();
}

/* ---- a tiny ADIF record builder ---- */
static char *fld(char *p, const char *tag, const char *val)
{
    p += sprintf(p, "<%s:%u>%s", tag, (unsigned)strlen(val), val);
    return p;
}
/* add a record to the fake LOG.ADI */
static void add(const char *call, int dxcc, const char *state, const char *conf,
                uint32_t id, uint32_t rev, int del)
{
    char *p = (char *)f_log + f_log_len;
    char n[8];
    p = fld(p, "CALL", call);
    p = fld(p, "QSO_DATE", "20250601");
    p = fld(p, "TIME_ON", "120000");
    p = fld(p, "BAND", "20M");
    p = fld(p, "MODE", "FT8");
    if (dxcc) { sprintf(n, "%d", dxcc); p = fld(p, "DXCC", n); }
    if (state) p = fld(p, "STATE", state);
    if (conf) p = fld(p, "LOTW_QSL_RCVD", conf);
    sprintf(n, "%lu", (unsigned long)id); p = fld(p, "APP_SHACKBOX_ID", n);
    sprintf(n, "%lu", (unsigned long)rev); p = fld(p, "APP_SHACKBOX_REV", n);
    if (del) p = fld(p, "APP_SHACKBOX_DEL", "1");
    p += sprintf(p, "<EOR>\n");
    f_log_len = (uint32_t)((uint8_t *)p - f_log);
}

static struct needed_extra ex_dxcc(int d)
{
    struct needed_extra e;
    memset(&e, 0, sizeof e);
    e.dxcc = (uint16_t)d;
    return e;
}

int main(void)
{
    struct needed_result r;

    /* a logbook: K1ABC (USA 291) logged then re-logged (rev 1 confirmed);
     * DL1ABC (Germany 230) logged then DELETED (rev 1) */
    add("K1ABC", 291, "MA", NULL, 1, 0, 0);
    add("K1ABC", 291, "MA", "Y", 1, 1, 0);
    add("DL1ABC", 230, NULL, NULL, 2, 0, 0);
    add("DL1ABC", 230, NULL, NULL, 2, 1, 1); /* deleted */
    g_next_id = 3;                            /* newest id = 2 */

    /* the setting turns the flags on; the card owner lends the heap and
     * rebuilds (no AWARDS.TXT on the fake card: the default all-awards mask) */
    CHECK(!needed_is_on());
    marks(1);
    CHECK(needed_is_on());             /* the card owner turned it on */
    CHECK(needed_is_indexed());        /* rebuilt from LOG.ADI */
    CHECK(f_needed_len > 0);           /* NEEDED.BIN was saved */

    /* USA worked (newest revision) -> not a new entity */
    struct needed_extra e = ex_dxcc(291);
    needed_flag("K1XYZ", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.on && r.flag != SBX_FLAG_NEW_ENTITY);
    /* Germany was DELETED -> it is NOT worked -> a new entity */
    e = ex_dxcc(230);
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.on && r.flag == SBX_FLAG_NEW_ENTITY);

    /* the setting off gives the heap back; on again LOADS the saved
     * NEEDED.BIN (not a rebuild) */
    marks(0);
    CHECK(!needed_is_on());
    marks(1);
    CHECK(needed_is_indexed());        /* loaded from NEEDED.BIN */
    e = ex_dxcc(230);
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.flag == SBX_FLAG_NEW_ENTITY); /* same answer after a load */

    /* the log grew (newest id now 7): the store built through 2 is STALE,
     * so the load is refused and it rebuilds */
    g_next_id = 8;
    marks(0);
    marks(1);
    CHECK(needed_is_indexed());        /* rebuilt for the newer log id */

    /* an empty logbook is still a valid (empty) index */
    marks(0);
    f_log_len = 0;
    f_needed_len = 0;
    g_next_id = 1;
    marks(1);
    CHECK(needed_is_indexed());
    needed_flag("DL1ABC", "20M", "FT8", NULL, NEEDED_PATH_DIRECT, &e, &r);
    CHECK(r.flag == SBX_FLAG_NEW_ENTITY); /* nothing worked: a new entity */

    marks(0);
    CHECK(!needed_is_on());
    return check_done("test_needed_card");
}

#else
int main(void)
{
    printf("test_needed_card: skipped (needs SBX_MODES_HOST_LIB)\n");
    return check_done("test_needed_card");
}
#endif
