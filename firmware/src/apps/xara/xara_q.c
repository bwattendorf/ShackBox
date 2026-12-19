/* XARA.BIN's card queue: see xara_q.h */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "xara.h"
#include "xara_q.h"
#include "xara_tx.h"

#undef LOG_TAG
#define LOG_TAG "xara"

#define MADE_ON   0x5D92                /* 2026-12-18: no clock in the app */
#define CFG_MAX   1024
#define CHUNK     512
#define POLL_MS   200

static struct xara_q_config cfg = { .mode = XARA_MODE_DEFAULT };
static uint32_t dir;                    /* \SHACKBOX\XARA; 0 not there */
static struct {
    int open;                           /* SEND.BIN being sent */
    struct fat_reader r;
    uint32_t size, at;
    uint8_t buf[CHUNK];
    int have, used;                     /* bytes in buf, given of them */
} snd;
static uint32_t last_ms;

static int up(int c)
{
    return c >= 'a' && c <= 'z' ? c - 32 : c;
}

/* @line starts with @key and '=': its value, else 0 */
static const char *value(const char *line, int n, const char *key, int *vn)
{
    int k = 0;

    while (key[k] && k < n && up(line[k]) == key[k])
        k++;
    if (key[k] || k >= n || line[k] != '=')
        return 0;
    *vn = n - k - 1;
    return line + k + 1;
}

int xara_q_parse(const char *text, int n, struct xara_q_config *c)
{
    struct xara_q_config v = *c;
    int i = 0, any = 0;

    while (i < n) {
        int s = i, e, vn;
        const char *p;

        while (i < n && text[i] != '\n')
            i++;
        e = i++;
        while (e > s && (text[e - 1] == '\r' || text[e - 1] == ' ' || text[e - 1] == '\t'))
            e--;
        while (s < e && (text[s] == ' ' || text[s] == '\t'))
            s++;
        if (s == e || text[s] == '#' || text[s] == ';')
            continue;
        if ((p = value(text + s, e - s, "TARGET", &vn))) {
            char t[XARA_CALL_MAX + 2];

            if (vn > XARA_CALL_MAX)
                continue;
            memcpy(t, p, (size_t)vn);
            t[vn] = 0;
            if (!xara_call_ok(t, v.target))
                any = 1;
        } else if ((p = value(text + s, e - s, "MODE", &vn))) {
            int m = 0;

            for (int j = 0; j < vn && p[j] >= '0' && p[j] <= '9' && m < 100000; j++)
                m = m * 10 + p[j] - '0';
            if (xara_mode_ok(m)) {
                v.mode = m;
                any = 1;
            }
        }
    }
    if (!any)
        return -1;
    *c = v;
    return 0;
}

void xara_q_config(struct xara_q_config *c)
{
    taskENTER_CRITICAL();
    *c = cfg;
    taskEXIT_CRITICAL();
}

void xara_q_ready(void)
{
    uint32_t home, cl, size;
    static char text[CFG_MAX];
    struct xara_q_config c = cfg;
    int r;

    if (!ic705_dir)
        return;                         /* no card: said already */
    if ((r = fat_mkdir(0, SDP_NEW_HOME, MADE_ON, 0, &home)) ||
        (r = fat_mkdir(home, SDP_D_XARA, MADE_ON, 0, &dir))) {
        LOGW("%s\\%s not made: %s; no card queue", SDP_NEW_PATH, SDP_D_XARA, error_name(r));
        dir = 0;
        return;
    }
    if (fat_find_in(dir, XARA_CFG_FILE, 0, &cl, &size)) {
        LOGI("no %s\\%s\\%s: CONNECT has no station to call", SDP_NEW_PATH, SDP_D_XARA, XARA_CFG_FILE);
        return;
    }
    if (size > CFG_MAX)
        size = CFG_MAX;
    if ((r = fat_load(cl, size, (uint8_t *)text, CFG_MAX))) {
        LOGW("%s: %s", XARA_CFG_FILE, error_name(r));
        return;
    }
    if (xara_q_parse(text, (int)size, &c)) {
        LOGW("%s: no TARGET= or MODE= line", XARA_CFG_FILE);
        return;
    }
    taskENTER_CRITICAL();
    cfg = c;
    taskEXIT_CRITICAL();
    xara_set_mode(c.mode);
    LOGI("%s: TARGET %s, MODE %d", XARA_CFG_FILE, c.target[0] ? c.target : "-", c.mode);
}

/* SEND.BIN into the session as it takes it; renamed SENT.BIN at its end */
static void send_poll(const struct xara_status *s)
{
    uint32_t cl;
    int r, n;

    if (!snd.open) {
        if (s->state != XARA_CONNECTED || fat_find_in(dir, XARA_SEND_FILE, 0, &cl, &snd.size))
            return;
        fat_reader_open(&snd.r, cl, snd.size);
        snd.open = 1;
        snd.at = 0;
        snd.have = snd.used = 0;
        LOGI("sending %s, %lu bytes", XARA_SEND_FILE, (unsigned long)snd.size);
    }
    if (s->state != XARA_CONNECTED) {   /* the session over: sent again from the start next time */
        snd.open = 0;
        return;
    }
    for (int turn = 0; turn < 8; turn++) {
        if (snd.used == snd.have) {
            if (snd.at >= snd.size)
                break;
            n = snd.size - snd.at < CHUNK ? (int)(snd.size - snd.at) : CHUNK;
            if ((r = fat_read_at(&snd.r, snd.at, snd.buf, (uint32_t)n))) {
                LOGW("%s: %s", XARA_SEND_FILE, error_name(r));
                snd.open = 0;
                return;
            }
            snd.at += (uint32_t)n;
            snd.have = n;
            snd.used = 0;
        }
        n = xara_send(snd.buf + snd.used, snd.have - snd.used);
        if (n <= 0)
            return;                     /* the session's queue full: next turn */
        snd.used += n;
    }
    if (snd.at >= snd.size && snd.used == snd.have) {
        snd.open = 0;
        fat_delete(dir, XARA_SENT_FILE);
        r = fat_rename(dir, XARA_SEND_FILE, XARA_SENT_FILE);
        LOGI("%s given to the session%s", XARA_SEND_FILE, r ? ", not renamed" : ": now " XARA_SENT_FILE);
    }
}

void xara_q_poll(void)
{
    struct xara_status s;
    uint8_t b[CHUNK];
    uint32_t now = (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
    int n, r;

    if (!dir || now - last_ms < POLL_MS || remote_busy())
        return;
    last_ms = now;
    if (xara_tx_on_air())
        return;                         /* no card work while a frame is on the air */
    xara_get(&s);
    if ((n = xara_read(b, sizeof b)) > 0 && (r = fat_append(dir, XARA_RECV_FILE, b, (uint32_t)n, MADE_ON, 0)))
        LOGW("%s: %s; %d bytes lost", XARA_RECV_FILE, error_name(r), n);
    send_poll(&s);
}
