/* MPAD, the memo pad: see mpad.h */
#undef LOG_TAG
#define LOG_TAG "mpad"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "memory.h"
#include "mpad.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"

#define MPAD_DATE       0x5B87          /* 2025-12-07: no clock yet (as memory.c) */
#define MPAD_SAVE_DELAY pdMS_TO_TICKS(3000)
#define MPAD_LINE       24              /* "1000.000000,NXDN-N\r\n" and room */

static struct mpad_memo memos[MPAD_N]; /* newest first */
static int memos_n;
static uint32_t memos_seq = 1;
static int mpad_unsaved;
static TickType_t mpad_changed_at;
static int mpad_card_read;              /* the card was read: writing may begin */

static char mpad_text[MPAD_N * MPAD_LINE + 512] __attribute__((aligned(4)));

/* ------------------------------------------------------------ the list */

int mpad_push(struct mpad_memo *list, int n, const struct mpad_memo *m)
{
    if (n > MPAD_N)
        n = MPAD_N;
    if (n < 0)
        n = 0;
    if (n == MPAD_N)
        n--;                            /* the oldest goes */
    memmove(&list[1], &list[0], (size_t)n * sizeof list[0]);
    list[0] = *m;
    return n + 1;
}

int mpad_count(void)
{
    return memos_n;
}

int mpad_get(int i, struct mpad_memo *out)
{
    int ok;

    taskENTER_CRITICAL();
    ok = i >= 0 && i < memos_n;
    if (ok)
        *out = memos[i];
    taskEXIT_CRITICAL();
    return ok;
}

static void mpad_touched(void)          /* inside the critical section */
{
    memos_seq++;
    mpad_unsaved = 1;
    mpad_changed_at = xTaskGetTickCount();
}

int mpad_write(uint32_t hz, int mode)
{
    struct mpad_memo m = { hz, (int8_t)mode };
    int done = 0;

    if (!hz)
        return 0;
    taskENTER_CRITICAL();
    if (!memos_n || memos[0].hz != hz || memos[0].mode != m.mode) {
        memos_n = mpad_push(memos, memos_n, &m);
        mpad_touched();
        done = 1;
    }
    taskEXIT_CRITICAL();
    return done;
}

void mpad_clear(void)
{
    taskENTER_CRITICAL();
    memset(memos, 0, sizeof memos);
    memos_n = 0;
    mpad_touched();
    taskEXIT_CRITICAL();
}

uint32_t mpad_seq(void)
{
    return memos_seq;
}

/* ------------------------------------------------------------ the text */

static int mpad_up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

/* @a and @b the same, case ignored */
static int mpad_same(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (mpad_up(*a) != mpad_up(*b))
            return 0;
    return *a == *b;
}

static char *mpad_trim(char *f)
{
    char *e;

    while (*f == ' ' || *f == '\t')
        f++;
    e = f + strlen(f);
    while (e > f && (e[-1] == ' ' || e[-1] == '\t'))
        *--e = 0;
    return f;
}

/* one line, changed in place: 1 a memo into @out, 0 nothing to read, -1 bad */
static int mpad_line(char *line, struct mpad_memo *out)
{
    char *comma, *f, *mode;
    uint32_t hz;
    int m;

    line = mpad_trim(line);
    if (!*line || *line == '#')
        return 0;
    if (!(comma = strchr(line, ',')))
        return -1;
    *comma = 0;
    f = mpad_trim(line);
    mode = mpad_trim(comma + 1);
    if (mpad_same(f, "FREQUENCY"))
        return 0;                       /* the header line */
    if (strchr(mode, ',') || !memory_parse_hz(f, &hz) || (m = memory_parse_mode(mode)) < 0)
        return -1;
    out->hz = hz;
    out->mode = (int8_t)m;
    return 1;
}

int mpad_parse(const char *in, struct mpad_memo *list, int *bad)
{
    char line[64];
    int found = 0, skipped = 0;

    memset(list, 0, MPAD_N * sizeof list[0]);
    while (*in) {
        int n = 0, r;
        struct mpad_memo m;

        while (*in && *in != '\n') {
            if (*in != '\r' && n < (int)sizeof line - 1)
                line[n++] = *in;
            in++;
        }
        if (*in)
            in++;
        line[n] = 0;
        r = mpad_line(line, &m);
        if (r > 0 && found < MPAD_N)
            list[found++] = m;          /* in the file's order: newest first */
        else if (r < 0)
            skipped++;
    }
    if (bad)
        *bad = skipped;
    return found;
}

int mpad_format(char *out, int size, const struct mpad_memo *list, int n)
{
    int k = format(out, size,
                   "# Open705 memo pad (MENU > RADIO > MPAD), newest first: FREQUENCY (MHz),MODE\r\n"
                   "# At most %d; MODE as the radio shows it.\r\n"
                   "FREQUENCY,MODE\r\n", MPAD_N);

    for (int i = 0; i < n && i < MPAD_N; i++) {
        if (!list[i].hz)
            continue;
        if (k >= size - MPAD_LINE)
            return -1;
        k += format(out + k, size - k, "%lu.%06lu,%s\r\n", (unsigned long)(list[i].hz / 1000000u),
                    (unsigned long)(list[i].hz % 1000000u), memory_mode_name(list[i].mode));
    }
    return k < size ? k : -1;
}

/* ------------------------------------------------------------ the card */

void mpad_load(void)
{
    static struct mpad_memo read[MPAD_N];
    uint32_t dir, cluster, size;
    int found, bad;

    mpad_card_read = 1;
    if (!ic705_dir || sdp_file_dir(SDF_MPAD, &dir) || fat_find_in(dir, MPAD_FILE, 0, &cluster, &size))
        return;                         /* none yet: written at the first change */
    if (size >= sizeof mpad_text || fat_load(cluster, size, (uint8_t *)mpad_text, sizeof mpad_text)) {
        LOGW("%s: too big, or not read", MPAD_FILE);
        return;
    }
    mpad_text[size] = 0;
    found = mpad_parse(mpad_text, read, &bad);
    taskENTER_CRITICAL();
    memcpy(memos, read, sizeof memos);
    memos_n = found;
    memos_seq++;
    taskEXIT_CRITICAL();
    if (bad)
        LOGW("%s: %d memos, %d lines skipped (not FREQUENCY,MODE)", MPAD_FILE, found, bad);
    else
        LOGI("%s: %d memos", MPAD_FILE, found);
}

static void mpad_save(void)
{
    static struct mpad_memo copy[MPAD_N];
    uint32_t dir;
    int n, k, r;

    taskENTER_CRITICAL();
    memcpy(copy, memos, sizeof copy);
    k = memos_n;
    mpad_unsaved = 0;                   /* a change from here on writes again */
    taskEXIT_CRITICAL();
    n = mpad_format(mpad_text, sizeof mpad_text, copy, k);
    if (n < 0) {
        LOGW("%s: does not fit", MPAD_FILE);
        return;
    }
    if ((r = sdp_file_dir(SDF_MPAD, &dir)) ||
        (r = fat_done(fat_write(dir, MPAD_FILE, (const uint8_t *)mpad_text, (uint32_t)n, MPAD_DATE, 0)))) {
        LOGW("%s: %s", MPAD_FILE, error_name(r));
        taskENTER_CRITICAL();
        mpad_unsaved = 1;               /* again in a while */
        mpad_changed_at = xTaskGetTickCount();
        taskEXIT_CRITICAL();
    }
}

void mpad_poll(void)
{
    if (mpad_card_read && mpad_unsaved && ic705_dir && xTaskGetTickCount() - mpad_changed_at >= MPAD_SAVE_DELAY)
        mpad_save();
}

void mpad_flush(void)
{
    if (mpad_card_read && mpad_unsaved && ic705_dir)
        mpad_save();
}
