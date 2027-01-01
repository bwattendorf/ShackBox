/* The DTMF memory: see dtmf.h */
#undef LOG_TAG
#define LOG_TAG "dtmf"
#include "FreeRTOS.h"
#include "task.h"
#include "dtmf.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"

#define DTMF_DATE       0x5B87          /* 2025-12-07: no clock yet (as mpad.c) */
#define DTMF_SAVE_DELAY pdMS_TO_TICKS(3000)
#define DTMF_LINE       (4 + DTMF_LEN + 2)      /* "16,<24 digits>\r\n" */

const int dtmf_speed_ms[DTMF_SPEEDS] = { 100, 200, 300, 500 };

static dtmf_code codes[DTMF_N];
static uint32_t codes_seq = 1;
static int dtmf_unsaved;
static TickType_t dtmf_changed_at;
static int dtmf_card_read;              /* the card was read: writing may begin */

static char dtmf_text[DTMF_N * DTMF_LINE + 512] __attribute__((aligned(4)));

/* ------------------------------------------------------------ the codes */

int dtmf_digit(int c)
{
    if (c >= 'a' && c <= 'd')
        c += 'A' - 'a';
    if ((c >= '0' && c <= '9') || (c >= 'A' && c <= 'D') || c == '*' || c == '#')
        return c;
    return 0;
}

int dtmf_clean(const char *in, char *out)
{
    int n = 0;

    memset(out, 0, DTMF_LEN + 1);       /* all of it: codes are compared whole */
    if (!in)
        return 0;
    for (; *in; in++) {
        int c = dtmf_digit(*in & 0xFF);

        if (*in == ' ' || *in == '\t')
            continue;
        if (!c || n >= DTMF_LEN) {
            memset(out, 0, DTMF_LEN + 1);
            return -1;
        }
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n;
}

int dtmf_get(int ch, char *out)
{
    int ok = ch >= 0 && ch < DTMF_N;

    out[0] = 0;
    if (!ok)
        return 0;
    taskENTER_CRITICAL();
    memcpy(out, codes[ch], sizeof codes[ch]);
    taskEXIT_CRITICAL();
    out[DTMF_LEN] = 0;
    return 1;
}

int dtmf_set(int ch, const char *code)
{
    dtmf_code c;

    if (ch < 0 || ch >= DTMF_N || dtmf_clean(code, c) < 0)
        return 0;
    taskENTER_CRITICAL();
    if (memcmp(codes[ch], c, sizeof c)) {
        memcpy(codes[ch], c, sizeof c);
        codes_seq++;
        dtmf_unsaved = 1;
        dtmf_changed_at = xTaskGetTickCount();
    }
    taskEXIT_CRITICAL();
    return 1;
}

uint32_t dtmf_seq(void)
{
    return codes_seq;
}

/* ------------------------------------------------------------ the text */

static char *dtmf_trim(char *f)
{
    char *e;

    while (*f == ' ' || *f == '\t')
        f++;
    e = f + strlen(f);
    while (e > f && (e[-1] == ' ' || e[-1] == '\t'))
        *--e = 0;
    return f;
}

/* one line, changed in place: 1 and *ch, @out a channel, 0 nothing to
 * read, -1 bad */
static int dtmf_line(char *line, int *ch, char *out)
{
    char *comma, *f;
    int n = 0, digits = 0;

    line = dtmf_trim(line);
    if (!*line || *line == '#')
        return 0;
    if (!(comma = strchr(line, ',')))
        return -1;
    *comma = 0;
    f = dtmf_trim(line);
    if ((f[0] == 'C' || f[0] == 'c') && (f[1] == 'H' || f[1] == 'h') && !f[2])
        return 0;                       /* the header line */
    for (; *f; f++, digits++) {
        if (*f < '0' || *f > '9' || digits >= 3)
            return -1;
        n = n * 10 + *f - '0';
    }
    if (!digits || n < 1 || n > DTMF_N || strchr(comma + 1, ',') || dtmf_clean(comma + 1, out) < 0)
        return -1;
    *ch = n - 1;
    return 1;
}

int dtmf_parse(const char *in, dtmf_code *list, int *bad)
{
    char line[80];
    int found = 0, skipped = 0;

    memset(list, 0, DTMF_N * sizeof list[0]);
    while (in && *in) {
        int n = 0, r, ch = 0, overlong = 0;
        dtmf_code c;

        while (*in && *in != '\n') {
            if (*in != '\r') {
                if (n < (int)sizeof line - 1)
                    line[n++] = *in;
                else
                    overlong = 1;
            }
            in++;
        }
        if (*in)
            in++;
        line[n] = 0;
        r = overlong ? -1 : dtmf_line(line, &ch, c);
        if (r > 0)
            memcpy(list[ch], c, sizeof c);      /* given twice: the last */
        else if (r < 0)
            skipped++;
    }
    for (int i = 0; i < DTMF_N; i++)
        found += list[i][0] != 0;
    if (bad)
        *bad = skipped;
    return found;
}

int dtmf_format(char *out, int size, const dtmf_code *list)
{
    int k = format(out, size,
                   "# Open705 DTMF memory (MENU > TOOLS > DTMF): CH (1-%d),CODE (0-9 A-D * #, at most %d)\r\n"
                   "CH,CODE\r\n", DTMF_N, DTMF_LEN);

    for (int i = 0; i < DTMF_N; i++) {
        int n = 0;

        while (n < DTMF_LEN && list[i][n])
            n++;
        if (!n)
            continue;
        if (k >= size - DTMF_LINE)
            return -1;
        k += format(out + k, size - k, "%d,", i + 1);
        for (int j = 0; j < n; j++)
            out[k++] = list[i][j];
        out[k++] = '\r';
        out[k++] = '\n';
        out[k] = 0;
    }
    return k < size ? k : -1;
}

/* ------------------------------------------------------------ the card */

void dtmf_load(void)
{
    static dtmf_code read[DTMF_N];
    uint32_t dir, cluster, size;
    int found, bad;

    dtmf_card_read = 1;
    if (!ic705_dir || sdp_file_dir(SDF_DTMF, &dir) || fat_find_in(dir, DTMF_FILE, 0, &cluster, &size))
        return;                         /* none yet: written at the first change */
    if (size >= sizeof dtmf_text || fat_load(cluster, size, (uint8_t *)dtmf_text, sizeof dtmf_text)) {
        LOGW("%s: too big, or not read", DTMF_FILE);
        return;
    }
    dtmf_text[size] = 0;
    found = dtmf_parse(dtmf_text, read, &bad);
    taskENTER_CRITICAL();
    memcpy(codes, read, sizeof codes);
    codes_seq++;
    taskEXIT_CRITICAL();
    if (bad)
        LOGW("%s: %d channels, %d lines skipped (not CH,CODE)", DTMF_FILE, found, bad);
    else
        LOGI("%s: %d channels", DTMF_FILE, found);
}

static void dtmf_save(void)
{
    static dtmf_code copy[DTMF_N];
    uint32_t dir;
    int n, r;

    taskENTER_CRITICAL();
    memcpy(copy, codes, sizeof copy);
    dtmf_unsaved = 0;                   /* a change from here on writes again */
    taskEXIT_CRITICAL();
    n = dtmf_format(dtmf_text, sizeof dtmf_text, copy);
    if (n < 0) {
        LOGW("%s: does not fit", DTMF_FILE);
        return;
    }
    if ((r = sdp_file_dir(SDF_DTMF, &dir)) ||
        (r = fat_done(fat_write(dir, DTMF_FILE, (const uint8_t *)dtmf_text, (uint32_t)n, DTMF_DATE, 0)))) {
        LOGW("%s: %s", DTMF_FILE, error_name(r));
        taskENTER_CRITICAL();
        dtmf_unsaved = 1;               /* again in a while */
        dtmf_changed_at = xTaskGetTickCount();
        taskEXIT_CRITICAL();
    }
}

void dtmf_poll(void)
{
    if (dtmf_card_read && dtmf_unsaved && ic705_dir && xTaskGetTickCount() - dtmf_changed_at >= DTMF_SAVE_DELAY)
        dtmf_save();
}

void dtmf_flush(void)
{
    if (dtmf_card_read && dtmf_unsaved && ic705_dir)
        dtmf_save();
}
