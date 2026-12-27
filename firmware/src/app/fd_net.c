/* MENU > DIGITAL > FIELD DAY's shared log: see fd_net.h */
#define LOG_TAG "fdnet"
#include "FreeRTOS.h"
#include "lib.h"
#include "log.h"
#include "page_mem.h"
#include "radio.h"
#include "shackbox_fdnet.h"
#include "fd_net.h"

static struct {
    int node;                           /* 0 never set */
    struct fd_net_io io;
    void *work;                         /* the log, lent from the heap while on; 0 off */
    uint32_t status_at;
    uint32_t saved;                     /* the last own number given to io.save_last */
} n;

int fd_net_mode(int m)
{
    switch (m) {
    case RADIO_CW: case RADIO_CWR:
        return SBX_FDNET_CW;
    case RADIO_LSB: case RADIO_USB: case RADIO_AM: case RADIO_FM:
    case RADIO_DV: case RADIO_DMR: case RADIO_YSF: case RADIO_P25: case RADIO_M17:
    case RADIO_NXDN48: case RADIO_NXDN96:
        return SBX_FDNET_PHONE;
    case RADIO_RTTY: case RADIO_RTTYR:
        return SBX_FDNET_DIGITAL;
    default:
        return -1;
    }
}

const char *fd_net_mode_name(int mode)
{
    return mode == SBX_FDNET_CW ? "CW" : mode == SBX_FDNET_PHONE ? "PH" : mode == SBX_FDNET_DIGITAL ? "DG" : "?";
}

static char up(char c)
{
    return c >= 'a' && c <= 'z' ? (char)(c - 32) : c;
}

int fd_net_exch(const char *t, char cls[FD_NET_EXCH_MAX + 1], char sec[FD_NET_EXCH_MAX + 1])
{
    int i = 0, d = 0, k = 0;

    cls[0] = sec[0] = 0;
    if (!t)
        return 0;
    while (t[i] == ' ')
        i++;
    while (t[i] >= '0' && t[i] <= '9' && d < 2)
        cls[d++] = t[i++];
    if (!d || (d == 2 && cls[0] == '0') || (d == 1 && cls[0] == '0'))
        goto no;
    if (up(t[i]) < 'A' || up(t[i]) > 'F')
        goto no;
    cls[d++] = up(t[i++]);
    cls[d] = 0;
    if (t[i] != ' ')
        goto no;
    while (t[i] == ' ')
        i++;
    while (k < FD_NET_EXCH_MAX && up(t[i]) >= 'A' && up(t[i]) <= 'Z')
        sec[k++] = up(t[i++]);
    sec[k] = 0;
    while (t[i] == ' ')
        i++;
    if (k < 2 || t[i])
        goto no;
    return 1;
no:
    cls[0] = sec[0] = 0;
    return 0;
}

uint32_t fd_net_unix(int y, int mo, int d, int hh, int mm, int ss)
{
    /* days from 1970-01-01 to y-mo-d (the proleptic Gregorian calendar,
     * the year from March so that February's day is the last) */
    int64_t yy = y - (mo <= 2), era, yoe, doy, doe;

    if (y < 2000 || y > 2105 || mo < 1 || mo > 12 || d < 1 || d > 31)
        return 0;
    era = yy / 400;
    yoe = yy - era * 400;
    doy = (153 * (mo + (mo > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return (uint32_t)((era * 146097 + doe - 719468) * 86400 + hh * 3600 + mm * 60 + ss);
}

/* the library's answers: broadcast */
static void send_cb(void *arg, const uint8_t *msg, int len)
{
    (void)arg;
    if (n.io.send)
        n.io.send(msg, len);
}

/* this node's highest own number to the card, when it moved */
static void keep_last(void)
{
    uint32_t last = sbx_fdnet_last_own_in(n.work);

    if (last != n.saved && n.io.save_last) {
        n.io.save_last(n.node, last);
        n.saved = last;
    }
}

int fd_net_start(int node, const struct fd_net_io *io, uint32_t now)
{
    uint32_t size = sbx_fdnet_work_size(), last;

    if (node < 1 || node > 255)
        return -2;
    if (n.work) {                       /* on already: the log for the new node from empty */
        sbx_fdnet_work_done(n.work);
    } else if (!(n.work = page_mem_take(size, "field day log"))) {
        return -6;
    }
    if (sbx_fdnet_work_init(n.work, size) || sbx_fdnet_init_in(n.work, node)) {
        fd_net_stop();
        return -2;
    }
    n.node = node;
    n.io = *io;
    last = n.io.load_last ? n.io.load_last(node) : 0;
    if (last)
        sbx_fdnet_resume_in(n.work, last);
    n.saved = last;
    n.status_at = now;                  /* a STATUS at once: the others answer */
    LOGI("node %d on, numbered on from %lu", node, (unsigned long)last);
    return 0;
}

int fd_net_node(void)
{
    return n.node;
}

int fd_net_on(void)
{
    return n.work != 0;
}

void fd_net_stop(void)
{
    n.io.send = 0;
    n.io.recv = 0;
    if (n.work) {
        sbx_fdnet_work_done(n.work);
        vPortFree(n.work);
        n.work = 0;
        LOGI("off, the log's memory given back");
    }
}

int fd_net_resume(const struct fd_net_io *io, uint32_t now)
{
    int r;

    if (!n.node)
        return 0;
    r = fd_net_start(n.node, io, now);
    return r ? r : n.node;
}

void fd_net_poll(uint32_t now)
{
    uint8_t msg[SBX_FDNET_MSG_MAX + 8];
    int len, heard = 0;

    if (!n.work || !n.io.recv)
        return;
    for (int i = 0; i < 16 && (len = n.io.recv(msg, sizeof msg)) > 0; i++) {
        sbx_fdnet_receive_in(n.work, msg, len, send_cb, 0);
        heard = 1;
    }
    if (heard)
        keep_last();                    /* ours, back from the others */
    if ((int32_t)(now - n.status_at) >= 0) {
        len = sbx_fdnet_status_in(n.work, msg, sizeof msg);
        if (len > 0)
            send_cb(0, msg, len);
        n.status_at = now + FD_NET_STATUS_MS;
    }
}

int fd_net_is_dupe(uint32_t khz, int mode, const char *call)
{
    return n.work ? sbx_fdnet_is_dupe_in(n.work, khz, mode, call) : -3;
}

void fd_net_tally(struct sbx_fdnet_tally *t)
{
    memset(t, 0, sizeof *t);
    if (n.work)
        sbx_fdnet_tally_in(n.work, t);
}

int fd_net_log(uint32_t utc, uint32_t khz, int mode, const char *call, const char *cls, const char *sec)
{
    uint8_t msg[SBX_FDNET_MSG_MAX];
    int dupe, len;

    if (!n.work)
        return -3;
    if (mode < SBX_FDNET_CW || mode > SBX_FDNET_DIGITAL)
        return -2;
    dupe = sbx_fdnet_is_dupe_in(n.work, khz, mode, call);
    if (dupe < 0)
        return -2;
    len = sbx_fdnet_log_in(n.work, utc, khz, mode, call, cls, sec, msg, sizeof msg);
    if (len == -1)
        return -1;
    if (len <= 0)
        return -2;
    send_cb(0, msg, len);
    keep_last();
    LOGI("logged %s %s %s %lu kHz %s%s", call, cls, sec, (unsigned long)khz, fd_net_mode_name(mode),
         dupe ? " (dupe)" : "");
    return dupe ? 1 : 0;
}

int fd_net_strike_last(void)
{
    struct sbx_fdnet_entry e, last;
    uint8_t msg[SBX_FDNET_MSG_MAX];
    int len, found = 0;

    if (!n.work)
        return -3;
    for (int i = 0; sbx_fdnet_entry_in(n.work, i, &e); i++)
        if (e.node == n.node && e.kind == 0 && e.state >= 0 && (!found || e.seq > last.seq)) {
            last = e;
            found = 1;
        }
    if (!found)
        return -4;
    len = sbx_fdnet_void_in(n.work, n.node, last.seq, msg, sizeof msg);
    if (len == -1)
        return -1;
    if (len <= 0)
        return -2;
    send_cb(0, msg, len);
    keep_last();
    LOGI("struck out %d-%lu %s", n.node, (unsigned long)last.seq, last.call);
    return 0;
}

int fd_net_row(int k, char *t, int size, int *state)
{
    struct sbx_fdnet_tally s;
    struct sbx_fdnet_entry e;
    int i;

    if (!n.work || k < 0)
        return 0;
    sbx_fdnet_tally_in(n.work, &s);
    i = (int)s.entries - 1 - k;
    if (i < 0 || !sbx_fdnet_entry_in(n.work, i, &e))
        return 0;
    if (e.kind == 1) {
        *state = 2;
        format(t, size, "%ld-%lu  VOID %ld-%lu", (long)e.node, (unsigned long)e.seq, (long)e.void_node,
               (unsigned long)e.void_seq);
    } else {
        *state = e.state;
        format(t, size, "%ld-%lu  %lu.%03lu %s  %s %s %s%s", (long)e.node, (unsigned long)e.seq,
               (unsigned long)(e.khz / 1000), (unsigned long)(e.khz % 1000), fd_net_mode_name(e.mode), e.call,
               e.class_, e.section, e.state == 0 ? "  DUPE" : e.state < 0 ? "  VOID" : "");
    }
    return 1;
}

/* @s into the library's feed_in (shackbox_fdnet.h) */
static void feed_in(const struct fd_net_station *s, struct sbx_fdnet_feed_in *in)
{
    memset(in, 0, sizeof *in);
    in->utc = s->utc;
    in->call = s->call;
    in->transmitters = s->transmitters;
    in->class_letter = s->class_letter;
    in->section = s->section;
    in->max_mw = s->max_mw;
    in->natural = s->natural;
    in->bonus = s->bonus;
    in->n_bonus = s->n_bonus;
    in->heard = s->heard;
    in->n_heard = s->n_heard;
}

int fd_net_feed_json(const struct fd_net_station *s, uint32_t from, uint8_t *out, int cap)
{
    struct sbx_fdnet_feed_in in;

    if (!n.work)
        return -3;
    feed_in(s, &in);
    return sbx_fdnet_feed_json_in(n.work, &in, from, out, cap);
}

int fd_net_log_json(const struct fd_net_station *s, uint32_t from, uint8_t *out, int cap)
{
    struct sbx_fdnet_feed_in in;

    if (!n.work)
        return -3;
    feed_in(s, &in);
    return sbx_fdnet_log_json_in(n.work, &in, from, out, cap);
}
