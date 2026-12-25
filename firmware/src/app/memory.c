/* MEMORY channels: see memory.h */
#define LOG_TAG "mem"
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "memory.h"
#include "radio.h"
#include "remote.h"
#include "sd_paths.h"

#define DATE       0x5B87               /* 2025-12-07: no clock yet (as call_log.c) */
#define SAVE_DELAY pdMS_TO_TICKS(3000)  /* a few writes in a row: one file */
#define LINE_MAX   (12 + 16 + 8 + MEM_NAME + 4)

static struct mem_ch chans[MEM_N];
static uint32_t chans_seq = 1;
static int unsaved;
static TickType_t changed_at;
static int card_read;                      /* the card was read: writing may begin */

/* the file's text, both ways (every channel's line, and the comments),
 * and the channels read or to write: from the heap while the card's task
 * reads or writes the file, not kept (about 11 KB) */
#define TEXT_MAX (MEM_N * LINE_MAX + 512)
struct file_job {
    struct mem_ch ch[MEM_N];
    char text[TEXT_MAX] __attribute__((aligned(4)));
};

static struct file_job *job_take(void)
{
    return heap_room(sizeof(struct file_job)) ? pvPortMalloc(sizeof(struct file_job)) : 0;
}

/* the radio's own names (radio_ui.c), for the file */
static const char *const names[RADIO_MODES] = {
    "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM",
    "DV", "DMR", "YSF", "P25", "M17", "NXDN-N", "NXDN", "RTTY-R", "FreeDV",
};

const char *memory_mode_name(int mode)
{
    return mode >= 0 && mode < RADIO_MODES ? names[mode] : "?";
}

int memory_get(int ch, struct mem_ch *out)
{
    if (ch < 0 || ch >= MEM_N)
        return 0;
    taskENTER_CRITICAL();
    *out = chans[ch];
    taskEXIT_CRITICAL();
    return out->hz != 0;
}

void memory_put(int ch, const struct mem_ch *c)
{
    if (ch < 0 || ch >= MEM_N)
        return;
    taskENTER_CRITICAL();
    if (c && c->hz) {
        chans[ch] = *c;
        chans[ch].name[MEM_NAME] = 0;
    } else {
        memset(&chans[ch], 0, sizeof chans[ch]);
    }
    chans_seq++;
    unsaved = 1;
    changed_at = xTaskGetTickCount();
    taskEXIT_CRITICAL();
}

uint32_t memory_seq(void)
{
    return chans_seq;
}

/* ------------------------------------------------------------ the text */

static int upper(int c)
{
    return c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c;
}

static int same_name(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if (upper(*a) != upper(*b))
            return 0;
    return *a == *b;
}

/* @s (ends at 0) as a whole number, at most @max: 1, or 0 if not one */
static int number(const char *s, uint32_t max, uint32_t *v)
{
    uint32_t n = 0;

    if (!*s)
        return 0;
    for (; *s; s++) {
        if (*s < '0' || *s > '9' || n > (max - (uint32_t)(*s - '0')) / 10)
            return 0;
        n = n * 10 + (uint32_t)(*s - '0');
    }
    *v = n;
    return 1;
}

/* "146.52", "146.520000" (MHz) or "146520000" (Hz) as Hz: 1, or 0 */
static int frequency(const char *s, uint32_t *hz)
{
    uint32_t mhz = 0, frac = 0;
    int digits = 0;
    const char *dot = strchr(s, '.');

    if (!dot)
        return number(s, 1000000000u, hz) && *hz;
    for (const char *p = s; p < dot; p++) {
        if (*p < '0' || *p > '9' || mhz > 1000)
            return 0;
        mhz = mhz * 10 + (uint32_t)(*p - '0');
    }
    for (const char *p = dot + 1; *p; p++) {
        if (*p < '0' || *p > '9' || digits == 6)
            return 0;
        frac = frac * 10 + (uint32_t)(*p - '0');
        digits++;
    }
    if (dot == s && !digits)
        return 0;
    for (; digits < 6; digits++)
        frac *= 10;
    *hz = mhz * 1000000u + frac;
    return *hz != 0 && mhz <= 1000;
}

int memory_parse_hz(const char *s, uint32_t *hz)
{
    return frequency(s, hz);
}

int memory_parse_mode(const char *s)
{
    for (int m = 0; m < RADIO_MODES; m++)
        if (same_name(s, names[m]))
            return m;
    return -1;
}

/* @f without the spaces around it, in place */
static char *trim(char *f)
{
    char *e;

    while (*f == ' ' || *f == '\t')
        f++;
    e = f + strlen(f);
    while (e > f && (e[-1] == ' ' || e[-1] == '\t'))
        *--e = 0;
    return f;
}

/* one line, @line (its own copy, changed); 1 a channel, 0 nothing to
 * read, -1 a bad line */
static int parse_line(char *line, struct mem_ch *out_list)
{
    char *f[4];
    int k = 0;
    uint32_t ch, hz;
    struct mem_ch c;

    line = trim(line);
    if (!*line || *line == '#')
        return 0;
    f[k++] = line;
    for (char *p = line; *p; p++)
        if (*p == ',') {
            *p = 0;
            if (k == 4)
                return -1;              /* a comma in the name */
            f[k++] = p + 1;
        }
    for (int i = 0; i < k; i++)
        f[i] = trim(f[i]);
    if (same_name(f[0], "CH"))
        return 0;                       /* the header line */
    if (k < 3 || !number(f[0], MEM_N, &ch) || ch < 1 || !frequency(f[1], &hz))
        return -1;
    memset(&c, 0, sizeof c);
    c.hz = hz;
    c.mode = (int8_t)memory_parse_mode(f[2]);
    if (c.mode < 0)
        return -1;
    if (k == 4) {
        int n = 0;

        for (const char *p = f[3]; *p && n < MEM_NAME; p++)
            if (*p >= ' ' && *p < 0x7F)
                c.name[n++] = *p;
    }
    out_list[ch - 1] = c;
    return 1;
}

int memory_parse(const char *in, struct mem_ch *out_list, int *bad)
{
    char line[96];
    int found = 0, skipped = 0;

    memset(out_list, 0, MEM_N * sizeof out_list[0]);
    while (*in) {
        int n = 0, r;

        while (*in && *in != '\n') {
            if (*in != '\r' && n < (int)sizeof line - 1)
                line[n++] = *in;
            in++;
        }
        if (*in)
            in++;
        line[n] = 0;
        r = parse_line(line, out_list);
        if (r > 0)
            found++;
        else if (r < 0)
            skipped++;
    }
    if (bad)
        *bad = skipped;
    /* a channel given twice counts once */
    found = 0;
    for (int i = 0; i < MEM_N; i++)
        found += out_list[i].hz != 0;
    return found;
}

int memory_format(char *out, int size, const struct mem_ch *in)
{
    int n = format(out, size,
                   "# Open705 memory channels: CH,FREQUENCY (MHz),MODE,NAME\r\n"
                   "# CH 1..%d; MODE as the radio shows it; NAME up to %d characters,\r\n"
                   "# no commas. The radio rewrites this file when they are changed on it.\r\n"
                   "CH,FREQUENCY,MODE,NAME\r\n", MEM_N, MEM_NAME);

    for (int i = 0; i < MEM_N; i++) {
        const struct mem_ch *c = &in[i];

        if (!c->hz)
            continue;
        if (n >= size - LINE_MAX)
            return -1;
        n += format(out + n, size - n, "%d,%lu.%06lu,%s,%s\r\n", i + 1,
                    (unsigned long)(c->hz / 1000000u), (unsigned long)(c->hz % 1000000u),
                    memory_mode_name(c->mode), c->name);
    }
    return n < size ? n : -1;
}

/* ------------------------------------------------------------ the card */

void memory_load(void)
{
    struct file_job *j;
    uint32_t dir, cluster, size;
    int found, bad;

    card_read = 1;
    if (!ic705_dir || sdp_file_dir(SDF_MEMORY, &dir) || fat_find_in(dir, MEM_FILE, 0, &cluster, &size))
        return;                         /* none yet: written at the first change */
    if (!(j = job_take())) {
        LOGW("%s: no room in the heap to read it", MEM_FILE);
        return;
    }
    if (size >= TEXT_MAX || fat_load(cluster, size, (uint8_t *)j->text, TEXT_MAX)) {
        LOGW("%s: too big, or not read", MEM_FILE);
        vPortFree(j);
        return;
    }
    j->text[size] = 0;
    found = memory_parse(j->text, j->ch, &bad);
    taskENTER_CRITICAL();
    memcpy(chans, j->ch, sizeof chans);
    chans_seq++;
    taskEXIT_CRITICAL();
    vPortFree(j);
    if (bad)
        LOGW("%s: %d channels, %d lines skipped (not CH,FREQUENCY,MODE,NAME)", MEM_FILE, found, bad);
    else
        LOGI("%s: %d channels", MEM_FILE, found);
}

static void save(void)
{
    struct file_job *j = job_take();
    uint32_t dir;
    int n, r;

    if (!j) {
        LOGW("%s: no room in the heap to write it: tried again", MEM_FILE);
        taskENTER_CRITICAL();
        changed_at = xTaskGetTickCount();   /* still unsaved: again in a while */
        taskEXIT_CRITICAL();
        return;
    }
    taskENTER_CRITICAL();
    memcpy(j->ch, chans, sizeof j->ch);
    unsaved = 0;                          /* a change from here on writes again */
    taskEXIT_CRITICAL();
    n = memory_format(j->text, TEXT_MAX, j->ch);
    if (n < 0) {
        LOGW("%s: does not fit", MEM_FILE);
        vPortFree(j);
        return;
    }
    r = sdp_file_dir(SDF_MEMORY, &dir);
    if (!r)
        r = fat_done(fat_write(dir, MEM_FILE, (const uint8_t *)j->text, (uint32_t)n, DATE, 0));
    vPortFree(j);
    if (r) {
        LOGW("%s: %s", MEM_FILE, error_name(r));
        taskENTER_CRITICAL();
        unsaved = 1;                      /* again in a while */
        changed_at = xTaskGetTickCount();
        taskEXIT_CRITICAL();
    }
}

void memory_poll(void)
{
    if (card_read && unsaved && ic705_dir && xTaskGetTickCount() - changed_at >= SAVE_DELAY)
        save();
}

void memory_flush(void)
{
    if (card_read && unsaved && ic705_dir)
        save();
}
