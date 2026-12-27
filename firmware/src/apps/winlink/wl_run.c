/* Winlink mail on the radio: see wl_run.h */
#include "FreeRTOS.h"
#include "task.h"
#include "ardop.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "pkt_link.h"
#include "remote.h"
#include "sd_paths.h"
#include "settings.h"
#include "shackbox_winlink.h"
#include "shackbox_wlgw.h"
#include "tcp_stream.h"
#include "wl_cfg.h"
#include "wl_run.h"

#undef LOG_TAG
#define LOG_TAG "wl"

#define DATE      0x5D92                /* 2026-12-18: a file's date (the message keeps its own) */
#define PUMP      256                   /* bytes moved a turn each way */
#define OFFERS    8                     /* proposals remembered (B2F offers up to 5 at once) */
#define MSG_EXTRA 1024                  /* a message's header lines, beside its body */

struct ent {
    uint8_t box;
    uint32_t num;
    struct wl_head h;
};

/* the page's memory (heap), while open */
struct mem {
    struct ent e[WL_INDEX_MAX];         /* sorted: box, then the highest number first */
    int n;
    uint32_t top[WL_BOXES];             /* the highest number seen in each box */
    /* the GUI's ask: filled while ask is 0, then ask set */
    struct {
        int box, route;
        uint32_t num, utc;
        char gw[WL_GW_MAX + 1];
        char to[WL_TO_IN + 1];
        char subject[WL_SUBJECT_IN + 1];
        char body[WL_BODY_IN + 1];
    } q;
    /* the session */
    int phase, route;
    uint32_t t0;
    char call[13], grid[7], gw[WL_GW_MAX + 1];
    struct { char mid[WL_MID_MAX + 1]; uint32_t size, csize; } offer[OFFERS];
    int offer_at;
    uint8_t *in;                        /* the message coming in: head room, then its bytes */
    uint32_t in_cap;
    char in_mid[WL_MID_MAX + 1];
    /* outbox reads: one sector kept */
    uint8_t sec[512] __attribute__((aligned(4)));
    uint32_t sec_num, sec_at;           /* its message, its place; sec_num 0 none */
    struct fat_reader rd;
    uint32_t rd_num;
    uint8_t pend[PUMP];                 /* ARDOP/PACKET: B2F's bytes the stream has not taken yet */
    int pend_n;
    char wlcfg[WL_CFG_TEXT_MAX];        /* WINLINK.TXT read into here (heap, while open) */
};

enum { PH_NONE, PH_TCP, PH_CMS, PH_LINK, PH_B2F };

static struct mem *volatile M;
static volatile int ask, stop, closing;
static char *volatile text;             /* a READ's answer, the GUI's to take */
static struct wl_status st;             /* under a critical section */
static char pass[WL_PASS_MAX + 1];      /* RAM only */

/* ------------------------------------------------------------ small parts */

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void status_line(int session, const char *line)
{
    taskENTER_CRITICAL();
    if (session >= 0)
        st.session = session;
    format(st.line, sizeof st.line, "%s", line);
    taskEXIT_CRITICAL();
}

static void counts(void)
{
    struct mem *m = M;
    int n[WL_BOXES] = { 0 };

    for (int i = 0; m && i < m->n; i++)
        n[m->e[i].box]++;
    taskENTER_CRITICAL();
    memcpy(st.n, n, sizeof n);
    st.gen++;
    taskEXIT_CRITICAL();
}

/* where entry (@box, @num) goes in the sorted list */
static int place(const struct mem *m, int box, uint32_t num)
{
    int i = 0;

    while (i < m->n && (m->e[i].box < box || (m->e[i].box == box && m->e[i].num > num)))
        i++;
    return i;
}

static int find(const struct mem *m, int box, uint32_t num)
{
    for (int i = 0; i < m->n; i++)
        if (m->e[i].box == box && m->e[i].num == num)
            return i;
    return -1;
}

static int find_mid(const struct mem *m, int box, const char *mid)
{
    for (int i = 0; i < m->n; i++)
        if (m->e[i].box == box && !strcmp(m->e[i].h.mid, mid))
            return i;
    return -1;
}

/* (the GUI reads the list a row at a time under the critical section) */
static int insert(struct mem *m, int box, uint32_t num, const struct wl_head *h)
{
    int i = place(m, box, num);

    if (m->n >= WL_INDEX_MAX)
        return -1;
    taskENTER_CRITICAL();
    memmove(&m->e[i + 1], &m->e[i], (size_t)(m->n - i) * sizeof m->e[0]);
    m->e[i].box = (uint8_t)box;
    m->e[i].num = num;
    m->e[i].h = *h;
    m->n++;
    taskEXIT_CRITICAL();
    if (num > m->top[box])
        m->top[box] = num;
    return 0;
}

static void drop(struct mem *m, int i)
{
    taskENTER_CRITICAL();
    memmove(&m->e[i], &m->e[i + 1], (size_t)(m->n - i - 1) * sizeof m->e[0]);
    m->n--;
    taskEXIT_CRITICAL();
}

static uint32_t next_num(const struct mem *m, int box)
{
    uint32_t t = m->top[box];

    if (box != WL_IN && m->top[box == WL_OUT ? WL_SENT : WL_OUT] > t)
        t = m->top[box == WL_OUT ? WL_SENT : WL_OUT];   /* O and S share numbers (a sent one is renamed) */
    return t + 1;
}

static int card_err(int r)
{
    return r == E_NOCARD ? WLR_NOCARD : r == E_NOMEM ? WLR_NOMEM : WLR_CARD;
}

/* our call (FT8's) and grid, from the settings */
static int my_station(char *call, char *grid)
{
    struct settings s;
    int n;

    settings_get(&s);
    for (n = 0; n < 12 && s.ft8_call[n]; n++)
        call[n] = (char)(s.ft8_call[n] >= 'a' && s.ft8_call[n] <= 'z' ? s.ft8_call[n] - 32 : s.ft8_call[n]);
    call[n] = 0;
    for (n = 0; n < 6 && s.ft8_grid[n]; n++)
        grid[n] = s.ft8_grid[n];
    grid[n] = 0;
    return call[0] && strlen(call) >= 3 ? 0 : -1;
}

/* ------------------------------------------------------------ the card */

struct scan {
    struct mem *m;
    uint32_t nums[WL_BOXES][WL_INDEX_MAX];
    int n[WL_BOXES];
};

static void seen(const char *name, uint32_t size, int is_dir, void *ctx)
{
    struct scan *s = ctx;
    int box, k;
    uint32_t num;

    if (is_dir || wl_name_parse(name, &box, &num) || size < WL_HEAD)
        return;
    if (num > s->m->top[box])
        s->m->top[box] = num;
    if (s->n[box] < WL_INDEX_MAX) {
        s->nums[box][s->n[box]++] = num;
        return;
    }
    for (k = 0; k < WL_INDEX_MAX; k++)  /* full: the newest kept */
        if (s->nums[box][k] < num) {
            s->nums[box][k] = num;
            return;
        }
}

/* message (@box, @num)'s folder, first cluster, size */
static int locate(int box, uint32_t num, uint32_t *dir, uint32_t *cl, uint32_t *size)
{
    char name[13];

    if (wl_name(box, num, name))
        return E_UNUSABLE;
    return sdp_find(SDP_WINLINK, name, dir, cl, size);
}

static int read_head(int box, uint32_t num, struct wl_head *h, uint8_t *sec)
{
    struct fat_reader r;
    uint32_t dir, cl, size;
    int e;

    if ((e = locate(box, num, &dir, &cl, &size)))
        return e;
    fat_reader_open(&r, cl, size);
    if ((e = fat_read_at(&r, 0, sec, WL_HEAD)))
        return e;
    if (wl_head_unpack(sec, h) || size != WL_HEAD + h->csize)
        return E_UNUSABLE;
    return 0;
}

/* WINLINK.TXT's PACKET route fields into the status (job 18 keeps no
 * settings byte). The KEY in the same file is a secret: it is parsed but
 * never kept, exposed or logged here; wlgw_run owns the key. A missing or
 * bad file leaves the defaults ("" gateway, not preferred). */
static void cfg_read(struct mem *m)
{
    struct wl_cfg c;
    uint32_t dir, cl, size;
    char pgw[WL_GW_MAX + 1];
    int prefer = 0;

    wl_cfg_default(&c);
    pgw[0] = 0;
    if (ic705_dir && !sdp_file_dir(SDF_WINLINK, &dir) &&
        !fat_find_in(dir, WINLINK_FILE, 0, &cl, &size) && size && size <= sizeof m->wlcfg &&
        !fat_load(cl, size, (uint8_t *)m->wlcfg, sizeof m->wlcfg)) {
        wl_cfg_parse(m->wlcfg, (int)size, &c);
        format(pgw, sizeof pgw, "%s", c.packet_gw);
        prefer = c.route == WL_CFG_ROUTE_PACKET;
    }
    memset(m->wlcfg, 0, sizeof m->wlcfg);   /* the key's copy, gone */
    memset(&c, 0, sizeof c);
    taskENTER_CRITICAL();
    memcpy(st.pkt_gw, pgw, sizeof st.pkt_gw);
    st.pkt_prefer = prefer;
    taskEXIT_CRITICAL();
}

static int job_load(struct mem *m)
{
    struct scan *s;
    struct wl_head h;
    int r, total = 0;

    if (!ic705_dir)
        return WLR_NOCARD;
    cfg_read(m);
    if (!heap_room(sizeof *s) || !(s = pvPortMalloc(sizeof *s)))
        return WLR_NOMEM;
    memset(s, 0, sizeof *s);
    s->m = m;
    r = sdp_each(SDP_WINLINK, seen, s);
    if (r && r != E_NOFILE) {
        vPortFree(s);
        return card_err(r);
    }
    for (int box = 0; box < WL_BOXES; box++)
        for (int k = 0; k < s->n[box]; k++) {
            if (read_head(box, s->nums[box][k], &h, m->sec)) {
                LOGW("a message file not read (box %d, %u)", box, (unsigned)s->nums[box][k]);
                continue;
            }
            if (insert(m, box, s->nums[box][k], &h)) {
                /* full: the oldest of the biggest box made way */
                break;
            }
            total++;
        }
    vPortFree(s);
    m->sec_num = 0;
    LOGI("%d messages", total);
    return WLR_OK;
}

/* a whole message file into the heap: *@buf (WL_HEAD + csize, room
 * rounded to sectors), its head */
static int load(int box, uint32_t num, uint8_t **buf, struct wl_head *h, uint32_t extra)
{
    uint32_t dir, cl, size, room;
    uint8_t *b;
    int r;

    if ((r = locate(box, num, &dir, &cl, &size)))
        return r == E_NOFILE ? WLR_NOT_FOUND : card_err(r);
    if (size > WL_HEAD + WL_IN_SIZE_MAX * 2)
        return WLR_BIG;
    room = (size + 511) & ~511u;
    if (!heap_room(room + extra) || !(b = pvPortMalloc(room)))
        return WLR_NOMEM;
    if ((r = fat_load(cl, size, b, room))) {
        vPortFree(b);
        return card_err(r);
    }
    if (wl_head_unpack(b, h) || size != WL_HEAD + h->csize) {
        vPortFree(b);
        return WLR_DAMAGED;
    }
    *buf = b;
    return WLR_OK;
}

/* @file (WL_HEAD + csize bytes, 4-byte aligned) as message @num of @box */
static int save(struct mem *m, int box, uint32_t num, const uint8_t *file, const struct wl_head *h)
{
    char name[13];
    uint32_t dir;
    int r;

    if (wl_name(box, num, name))
        return WLR_CARD;
    if ((r = sdp_write_dir(SDP_WINLINK, DATE, 0, &dir)) ||
        (r = fat_done(fat_write(dir, name, file, WL_HEAD + h->csize, DATE, 0))))
        return card_err(r);
    if (insert(m, box, num, h))
        m->top[box] = num;              /* listed no more, but its number used */
    return WLR_OK;
}

/* ------------------------------------------------------------ reading */

/* "Date: 2026/12/18 14:05" */
static uint32_t date_of(const char *s)
{
    int v[5] = { 0 }, k = 0;

    for (; *s && k < 5; s++) {
        if (*s >= '0' && *s <= '9') {
            v[k] = v[k] * 10 + *s - '0';
            if (s[1] < '0' || s[1] > '9')
                k++;
        }
    }
    if (k < 5 || v[0] < 2000 || v[1] < 1 || v[1] > 12 || v[2] < 1 || v[2] > 31 || v[3] > 23 || v[4] > 59)
        return 0;
    return wl_unix_from(v[0], v[1], v[2], v[3], v[4]);
}

/* text for the screen: printable ASCII, a line feed for CR LF */
static int show_text(char *out, int at, int cap, const char *s, int n)
{
    for (int i = 0; i < n && at < cap - 1; i++) {
        char c = s[i];

        if (c == '\r')
            continue;
        out[at++] = c == '\n' || c == '\t' || (c >= ' ' && c <= '~') ? c : '?';
    }
    out[at] = 0;
    return at;
}

static int show_str(char *out, int at, int cap, const char *s)
{
    return show_text(out, at, cap, s, (int)strlen(s));
}

static const char *const hdrs[] = { "From", "To", "Cc", "Subject", "Date" };

static int job_read(struct mem *m)
{
    struct wl_head h;
    uint8_t *file = 0, *raw;
    char *t, v[128], name[64];
    int r, n, at = 0, off = 0, files = 0;
    int box = m->q.box;

    if ((r = load(box, m->q.num, &file, &h, 0)))
        return r;
    if (h.size > WL_IN_SIZE_MAX * 2) {
        vPortFree(file);
        return WLR_BIG;
    }
    if (!heap_room(h.size + 1 + WL_TEXT_MAX) || !(raw = pvPortMalloc(h.size + 1))) {
        vPortFree(file);
        return WLR_NOMEM;
    }
    n = sbx_wl_decompress(file + WL_HEAD, (int)h.csize, raw, (int)h.size);
    vPortFree(file);
    if (n < 0 || sbx_wl_read_check(raw, n) < 0) {
        vPortFree(raw);
        return WLR_DAMAGED;
    }
    if (!(t = pvPortMalloc(WL_TEXT_MAX))) {
        vPortFree(raw);
        return WLR_NOMEM;
    }
    t[0] = 0;
    for (unsigned k = 0; k < sizeof hdrs / sizeof hdrs[0]; k++)
        for (int i = 0; i < WL_TO_MAX * 2; i++) {
            if (sbx_wl_read_header(raw, n, hdrs[k], i, v, sizeof v) < 0)
                break;
            at = show_str(t, at, WL_TEXT_MAX, hdrs[k]);
            at = show_str(t, at, WL_TEXT_MAX, ": ");
            at = show_str(t, at, WL_TEXT_MAX, v);
            at = show_str(t, at, WL_TEXT_MAX, "\n");
        }
    at = show_str(t, at, WL_TEXT_MAX, "\n");
    r = sbx_wl_read_body(raw, n, &off);
    if (r > 0 && off >= 0 && off + r <= n)
        at = show_text(t, at, WL_TEXT_MAX, (const char *)raw + off, r);
    while (sbx_wl_read_file(raw, n, files, name, sizeof name, &off) >= 0)
        files++;
    if (files) {
        format(v, sizeof v, "\n[%d attached file(s), not shown]\n", files);
        at = show_str(t, at, WL_TEXT_MAX, v);
    }
    if (at >= WL_TEXT_MAX - 1)
        format(t + WL_TEXT_MAX - 8, 8, "\n[...]");
    vPortFree(raw);
    taskENTER_CRITICAL();
    if (!text) {
        text = t;
        t = 0;
    }
    taskEXIT_CRITICAL();
    if (t)
        vPortFree(t);
    return WLR_OK;
}

int wl_body_of(uint32_t num, void (*fn)(const char *s, int n, void *ctx), void *ctx)
{
    struct wl_head h;
    uint8_t *file = 0, *raw;
    int r, n, off = 0;

    if (!ic705_dir)
        return WLR_NOCARD;
    if ((r = load(WL_IN, num, &file, &h, 0)))
        return r;
    if (!heap_room(h.size + 1) || !(raw = pvPortMalloc(h.size + 1))) {
        vPortFree(file);
        return WLR_NOMEM;
    }
    n = sbx_wl_decompress(file + WL_HEAD, (int)h.csize, raw, (int)h.size);
    vPortFree(file);
    r = n < 0 ? -1 : sbx_wl_read_body(raw, n, &off);
    if (r < 0 || off < 0 || off + r > n) {
        vPortFree(raw);
        return WLR_DAMAGED;
    }
    for (int i = 0; i < r; i += 512)
        fn((const char *)raw + off + i, r - i < 512 ? r - i : 512, ctx);
    vPortFree(raw);
    return WLR_OK;
}

/* ------------------------------------------------------------ writing */

/* a message made, compressed and put in the outbox: To @to (@n_to of
 * them), @subject, @body (CRLF lines), @flags */
static int outbox_put(struct mem *m, char to[][WL_ADDR_MAX + 1], int n_to, const char *subject,
                      const char *body, int body_n, uint32_t utc, int flags)
{
    struct wl_head h;
    char call[13], grid[7], mid[13];
    uint8_t seed[32], *msg, *file;
    int y, mo, d, hh, mi, len, cap, c, r;
    uint32_t num = next_num(m, WL_OUT);

    if (my_station(call, grid))
        return WLR_NO_CALL;
    if (wl_unix_split(utc, &y, &mo, &d, &hh, &mi))
        return WLR_NO_CLOCK;
    if (m->n >= WL_INDEX_MAX)
        return WLR_FULL;
    cap = body_n + MSG_EXTRA;
    c = WL_HEAD + cap + cap / 8 + 64;   /* LZHUF's worst case, and the head */
    if (!heap_room((size_t)(cap + c)) || !(msg = pvPortMalloc((size_t)cap)))
        return WLR_NOMEM;
    if (!(file = pvPortMalloc((size_t)c))) {
        vPortFree(msg);
        return WLR_NOMEM;
    }
    /* the message ID: Winlink's own way, from what makes this one unique */
    memset(seed, 0, sizeof seed);
    memcpy(seed, &utc, 4);
    memcpy(seed + 4, &num, 4);
    memcpy(seed + 8, call, strlen(call));
    seed[24] = (uint8_t)(now_ms() & 0xFF);
    sbx_wl_make_mid(seed, sizeof seed, mid);
    r = sbx_wl_msg_begin(msg, cap, mid, y, mo, d, hh, mi, call, subject, call);
    for (int i = 0; r >= 0 && i < n_to; i++)
        r = sbx_wl_msg_to(to[i]);
    if (r >= 0)
        r = sbx_wl_msg_body((const uint8_t *)body, body_n);
    len = r >= 0 ? sbx_wl_msg_finish() : r;
    if (len < 0) {
        vPortFree(msg);
        vPortFree(file);
        return len == SBX_WL_M_BAD_CHAR || len == SBX_WL_M_TOO_LONG ? WLR_BAD_TO : WLR_TOO_LONG;
    }
    r = sbx_wl_compress(msg, len, file + WL_HEAD, c - WL_HEAD);
    vPortFree(msg);
    if (r < 0) {
        vPortFree(file);
        return WLR_TOO_LONG;
    }
    memset(&h, 0, sizeof h);
    format(h.mid, sizeof h.mid, "%s", mid);
    h.size = (uint32_t)len;
    h.csize = (uint32_t)r;
    h.date = utc - utc % 60;
    h.flags = (uint16_t)flags;
    format(h.who, sizeof h.who, "%s", to[0]);
    format(h.subject, sizeof h.subject, "%s", subject);
    wl_head_pack(&h, file);
    r = save(m, WL_OUT, num, file, &h);
    vPortFree(file);
    if (!r)
        LOGI("message %s into the outbox (%u bytes)", mid, (unsigned)h.csize);
    return r;
}

static int job_compose(struct mem *m)
{
    char to[WL_TO_MAX][WL_ADDR_MAX + 1], *body;
    int n_to, n, r;

    if (!m->q.utc)
        return WLR_NO_CLOCK;
    if ((n_to = wl_to_split(m->q.to, to)) <= 0)
        return WLR_BAD_TO;
    if (wl_subject_ok(m->q.subject))
        return WLR_BAD_SUBJECT;
    if (!heap_room(WL_BODY_IN * 2 + 2) || !(body = pvPortMalloc(WL_BODY_IN * 2 + 2)))
        return WLR_NOMEM;
    n = wl_body_crlf(m->q.body, body, WL_BODY_IN * 2 + 2);
    r = n < 0 || n > WL_BODY_IN ? WLR_TOO_LONG : outbox_put(m, to, n_to, m->q.subject, body, n, m->q.utc, 0);
    vPortFree(body);
    return r;
}

static int job_catalog(struct mem *m)
{
    char to[1][WL_ADDR_MAX + 1];
    uint8_t body[64];
    int n;

    if (!m->q.utc)
        return WLR_NO_CLOCK;
    if ((n = sbx_wlgw_catalog_body(SBX_WLGW_PUB_PACTOR, body, sizeof body)) < 0)
        return WLR_TOO_LONG;
    format(to[0], sizeof to[0], "%s", SBX_WLGW_INQUIRY);
    return outbox_put(m, to, 1, SBX_WLGW_REQUEST, (const char *)body, n, m->q.utc, WL_F_CATALOG);
}

static int job_delete(struct mem *m)
{
    uint32_t dir, cl, size;
    char name[13];
    int i = find(m, m->q.box, m->q.num), r;

    if (i < 0 || wl_name(m->q.box, m->q.num, name))
        return WLR_NOT_FOUND;
    r = locate(m->q.box, m->q.num, &dir, &cl, &size);
    if (!r)
        r = fat_done(fat_delete(dir, name));
    if (r && r != E_NOFILE)
        return card_err(r);
    drop(m, i);
    m->sec_num = 0;
    return WLR_OK;
}

/* ------------------------------------------------------------ the store (the library's callbacks) */

static int st_outbox_len(void *ctx)
{
    struct mem *m = ctx;
    int n = 0;

    for (int i = 0; i < m->n; i++)
        n += m->e[i].box == WL_OUT;
    return n;
}

static int st_outbox_info(void *ctx, int index, struct sbx_wl_out_info *out)
{
    struct mem *m = ctx;

    for (int i = 0; i < m->n; i++)
        if (m->e[i].box == WL_OUT && index-- == 0) {
            memset(out, 0, sizeof *out);
            format(out->mid, sizeof out->mid, "%s", m->e[i].h.mid);
            out->size = m->e[i].h.size;
            out->csize = m->e[i].h.csize;
            format(out->title, sizeof out->title, "%s", m->e[i].h.subject);
            return 1;
        }
    return 0;
}

static int st_outbox_read(void *ctx, const char *mid, uint32_t offset, uint8_t *buf, int cap)
{
    struct mem *m = ctx;
    int i = find_mid(m, WL_OUT, mid), got = 0;
    uint32_t dir, cl, size, num;

    if (i < 0 || offset >= m->e[i].h.csize)
        return 0;
    num = m->e[i].num;
    if (m->rd_num != num) {
        if (locate(WL_OUT, num, &dir, &cl, &size))
            return 0;
        fat_reader_open(&m->rd, cl, size);
        m->rd_num = num;
        m->sec_num = 0;
    }
    if ((uint32_t)cap > m->e[i].h.csize - offset)
        cap = (int)(m->e[i].h.csize - offset);
    while (got < cap) {
        uint32_t at = WL_HEAD + offset + (uint32_t)got, s = at & ~511u, k;

        if (m->sec_num != num || m->sec_at != s) {
            uint32_t n = m->rd.size - s < 512 ? m->rd.size - s : 512;

            if (fat_read_at(&m->rd, s, m->sec, n))
                break;
            m->sec_num = num;
            m->sec_at = s;
        }
        k = 512 - (at - s);
        if (k > (uint32_t)(cap - got))
            k = (uint32_t)(cap - got);
        memcpy(buf + got, m->sec + (at - s), k);
        got += (int)k;
    }
    return got;
}

static void st_outbox_result(void *ctx, const char *mid, int result)
{
    struct mem *m = ctx;
    int i = find_mid(m, WL_OUT, mid);
    uint32_t dir, cl, size, num;
    char from[13], to[13];
    struct wl_head h;

    if (i < 0 || (result != SBX_WL_SENT && result != SBX_WL_ALREADY_HAD))
        return;
    num = m->e[i].num;
    h = m->e[i].h;
    if (wl_name(WL_OUT, num, from) || wl_name(WL_SENT, num, to) || locate(WL_OUT, num, &dir, &cl, &size) ||
        fat_rename(dir, from, to)) {
        LOGW("message %s sent, but not moved to the sent box", mid);
        return;
    }
    drop(m, i);
    insert(m, WL_SENT, num, &h);
    m->rd_num = m->sec_num = 0;
}

static int st_inbox_offer(void *ctx, const char *mid, uint32_t size, uint32_t csize, uint32_t *resume)
{
    struct mem *m = ctx;
    int k;

    (void)resume;                       /* never RESUME: a cut-off message comes again whole */
    if (find_mid(m, WL_IN, mid) >= 0)
        return SBX_WL_REJECT;
    if (!ic705_dir || m->n >= WL_INDEX_MAX || size > WL_IN_SIZE_MAX || csize > WL_IN_SIZE_MAX ||
        !heap_room(WL_HEAD + csize + size + 1)) {
        LOGI("message %s (%u bytes) left for later", mid, (unsigned)size);
        return SBX_WL_DEFER;
    }
    k = m->offer_at++ % OFFERS;
    format(m->offer[k].mid, sizeof m->offer[k].mid, "%s", mid);
    m->offer[k].size = size;
    m->offer[k].csize = csize;
    return SBX_WL_ACCEPT;
}

static void in_free(struct mem *m)
{
    if (m->in)
        vPortFree(m->in);
    m->in = 0;
    m->in_cap = 0;
    m->in_mid[0] = 0;
}

static int st_inbox_write(void *ctx, const char *mid, uint32_t offset, const uint8_t *data, int len)
{
    struct mem *m = ctx;

    if (strcmp(m->in_mid, mid)) {
        uint32_t csize = 0;

        for (int k = 0; k < OFFERS; k++)
            if (!strcmp(m->offer[k].mid, mid))
                csize = m->offer[k].csize;
        in_free(m);
        if (!csize || !heap_room(WL_HEAD + csize) || !(m->in = pvPortMalloc(WL_HEAD + csize)))
            return 0;
        m->in_cap = csize;
        format(m->in_mid, sizeof m->in_mid, "%s", mid);
    }
    if (len < 0 || offset > m->in_cap || (uint32_t)len > m->in_cap - offset)
        return 0;
    memcpy(m->in + WL_HEAD + offset, data, (size_t)len);
    return 1;
}

static int st_inbox_read(void *ctx, const char *mid, uint32_t offset, uint8_t *buf, int cap)
{
    struct mem *m = ctx;

    if (strcmp(m->in_mid, mid) || offset >= m->in_cap)
        return 0;
    if ((uint32_t)cap > m->in_cap - offset)
        cap = (int)(m->in_cap - offset);
    memcpy(buf, m->in + WL_HEAD + offset, (size_t)cap);
    return cap;
}

/* the received message's From, Subject and Date for its head */
static void head_of(const uint8_t *raw, int n, struct wl_head *h)
{
    char v[128];

    if (sbx_wl_read_header(raw, n, "From", 0, v, sizeof v) >= 0)
        format(h->who, sizeof h->who, "%s", v);
    if (sbx_wl_read_header(raw, n, "Subject", 0, v, sizeof v) >= 0)
        format(h->subject, sizeof h->subject, "%s", v);
    if (sbx_wl_read_header(raw, n, "Date", 0, v, sizeof v) >= 0)
        h->date = date_of(v);
}

static void st_inbox_done(void *ctx, const char *mid, int ok)
{
    struct mem *m = ctx;
    struct wl_head h;
    uint8_t *raw;
    uint32_t size = 0;
    int n, r;

    if (!ok || strcmp(m->in_mid, mid)) {
        in_free(m);
        return;
    }
    for (int k = 0; k < OFFERS; k++)
        if (!strcmp(m->offer[k].mid, mid))
            size = m->offer[k].size;
    memset(&h, 0, sizeof h);
    format(h.mid, sizeof h.mid, "%s", mid);
    h.size = size;
    h.csize = m->in_cap;
    if (size && heap_room(size + 1) && (raw = pvPortMalloc(size + 1))) {
        if ((n = sbx_wl_decompress(m->in + WL_HEAD, (int)m->in_cap, raw, (int)size)) > 0)
            head_of(raw, n, &h);
        vPortFree(raw);
    }
    wl_head_pack(&h, m->in);
    r = save(m, WL_IN, next_num(m, WL_IN), m->in, &h);
    if (r)
        LOGE("message %s received but not written to the card", mid);
    in_free(m);
}

static int st_password(void *ctx, const char *call, char *out, int cap)
{
    int n = 0;

    (void)ctx, (void)call;
    taskENTER_CRITICAL();
    while (pass[n] && n < cap - 1) {
        out[n] = pass[n];
        n++;
    }
    out[n] = 0;
    taskEXIT_CRITICAL();
    return n;                           /* lent: the library clears its copy once used */
}

/* ------------------------------------------------------------ the session */

/* the over-the-air byte stream the B2F session rides: ARDOP's or the
 * packet link's. The two link states line up (WAIT/UP/ENDED = 0/1/2), so
 * the PH_LINK/PH_B2F code below uses the ARDOP_LINK_* names for both. */
_Static_assert((int)ARDOP_LINK_WAIT == (int)PKT_DATA_WAIT && (int)ARDOP_LINK_UP == (int)PKT_DATA_UP &&
                   (int)ARDOP_LINK_ENDED == (int)PKT_DATA_ENDED,
               "ARDOP and packet link states must line up");
static int ota_read(struct mem *m, uint8_t *b, int cap)
{
    return m->route == WL_ROUTE_PACKET ? pkt_link_data_read(b, cap) : ardop_data_read(b, cap);
}
static int ota_write(struct mem *m, const uint8_t *b, int n)
{
    return m->route == WL_ROUTE_PACKET ? pkt_link_data_write(b, n) : ardop_data_write(b, n);
}
static int ota_link(struct mem *m, int *idle)
{
    return m->route == WL_ROUTE_PACKET ? pkt_link_data_link(idle) : ardop_data_link(idle);
}

static void session_end(struct mem *m, int x, const char *line)
{
    if (m->route == WL_ROUTE_TELNET)
        tcp_stream_close();
    else if (m->route == WL_ROUTE_PACKET)
        pkt_link_data_detach();
    else
        ardop_data_detach();
    in_free(m);
    m->phase = PH_NONE;
    m->rd_num = m->sec_num = 0;
    taskENTER_CRITICAL();
    st.want_disc = m->route == WL_ROUTE_ARDOP || m->route == WL_ROUTE_PACKET;
    st.job = WLJ_NONE;
    st.last_job = WLJ_CONNECT;
    st.result = x == WLX_DONE ? WLR_OK : WLR_CARD;
    taskEXIT_CRITICAL();
    status_line(x, line);
    LOGI("session over: %s", line);
}

static int job_connect(struct mem *m)
{
    static const struct sbx_wl_store_ops ops0 = {
        0, st_outbox_len, st_outbox_info, st_outbox_read, st_outbox_result, st_inbox_offer,
        st_inbox_write, st_inbox_read, st_inbox_done, st_password,
    };
    static struct sbx_wl_store_ops ops;

    if (my_station(m->call, m->grid))
        return WLR_NO_CALL;
    if (!wl_password_known())
        return WLR_NO_PASS;
    if (!ic705_dir)
        return WLR_NOCARD;
    ops = ops0;
    ops.ctx = m;
    sbx_wl_set_store(&ops);
    m->route = m->q.route;
    m->t0 = now_ms();
    m->pend_n = 0;
    m->offer_at = 0;
    memset(m->offer, 0, sizeof m->offer);
    taskENTER_CRITICAL();
    st.route = m->route;
    st.sent = st.received = 0;
    st.done = st.total = 0;
    st.want_disc = 0;
    taskEXIT_CRITICAL();
    if (m->route == WL_ROUTE_TELNET) {
        if (tcp_stream_open(SBX_WLCMS_HOST, SBX_WLCMS_PORT, 0, 0))
            return WLR_NOMEM;
        m->phase = PH_TCP;
        status_line(WLX_CONNECTING, "Connecting to the CMS over Wi-Fi");
    } else if (m->route == WL_ROUTE_PACKET) {
        format(m->gw, sizeof m->gw, "%s", m->q.gw);
        if (pkt_link_data_attach())
            return WLR_NOMEM;
        m->phase = PH_LINK;
        status_line(WLX_CONNECTING, "Waiting for the packet connection (CONNECT)");
    } else {
        format(m->gw, sizeof m->gw, "%s", m->q.gw);
        if (ardop_data_attach())
            return WLR_NOMEM;
        m->phase = PH_LINK;
        status_line(WLX_CONNECTING, "Waiting for the ARDOP connection (CONNECT)");
    }
    return WLR_OK;
}

static void events(struct mem *m)
{
    char mid[13], line[80];
    int ev, err;

    while ((ev = sbx_wl_event(mid, &err)) > 0) {
        switch (ev) {
        case SBX_WL_EV_LOGGED_IN:
            status_line(WLX_MAIL, "Logged in");
            LOGI("logged in");
            break;
        case SBX_WL_EV_SENT:
        case SBX_WL_EV_ALREADY_HAD:
            taskENTER_CRITICAL();
            st.sent++;
            taskEXIT_CRITICAL();
            format(line, sizeof line, "Sent %s", mid);
            status_line(-1, line);
            LOGI("sent %s", mid);
            break;
        case SBX_WL_EV_RECEIVED:
            taskENTER_CRITICAL();
            st.received++;
            taskEXIT_CRITICAL();
            format(line, sizeof line, "Received %s", mid);
            status_line(-1, line);
            LOGI("received %s", mid);
            counts();
            break;
        case SBX_WL_EV_DEFERRED:
            format(line, sizeof line, "Left for later: %s", mid);
            status_line(-1, line);
            break;
        case SBX_WL_EV_RECEIVE_FAILED:
            format(line, sizeof line, "Not received: %s", mid);
            status_line(-1, line);
            break;
        }
    }
    (void)m;
}

/* why it failed, for the status line */
static void failed_line(struct mem *m, char *line, int size)
{
    char t[64];

    t[0] = 0;
    if (m->phase == PH_CMS && sbx_wlcms_login_error()) {
        sbx_wlcms_error_text(t, sizeof t);
        format(line, size, "Login refused%s%s", t[0] ? ": " : "", t);
        return;
    }
    switch (sbx_wl_error()) {
    case SBX_WL_E_LOGIN:
        format(line, size, "%s", "Login refused: check the password");
        return;
    case SBX_WL_E_NO_PASSWORD:
        format(line, size, "%s", "No password");
        return;
    case SBX_WL_E_TIMEOUT:
        format(line, size, "%s", "Timed out");
        return;
    case SBX_WL_E_LINK_LOST:
        format(line, size, "%s", "Connection lost");
        return;
    case SBX_WL_E_REMOTE:
        sbx_wl_error_text(t, sizeof t);
        format(line, size, "Refused%s%s", t[0] ? ": " : "", t);
        return;
    case SBX_WL_E_STORE:
        format(line, size, "%s", "Card or memory problem");
        return;
    }
    sbx_wl_error_text(t, sizeof t);
    format(line, size, "Failed%s%s", t[0] ? ": " : "", t);
}

static void session_turn(struct mem *m)
{
    uint8_t b[PUMP];
    uint32_t now = now_ms();
    int n, err, s, idle = 1, link;
    char line[80];

    if (m->phase == PH_TCP) {
        s = tcp_stream_state(&err);
        if (s == TCPS_OPENING)
            return;
        if (s != TCPS_OPEN) {
            format(line, sizeof line, "Wi-Fi: %s", tcp_stream_name(s));
            session_end(m, WLX_FAILED, line);
            return;
        }
        sbx_wl_config(SBX_WL_CLIENT, m->call, SBX_WLCMS_TARGET, m->grid, 0, 0);
        if (sbx_wlcms_begin(0, now)) {
            session_end(m, WLX_FAILED, "Not started");
            return;
        }
        m->phase = PH_CMS;
        status_line(WLX_LOGIN, "Logging in to the CMS");
    }
    if (m->phase == PH_LINK) {
        const char *name = m->route == WL_ROUTE_PACKET ? "Packet" : "ARDOP";

        link = ota_link(m, 0);
        if (link == ARDOP_LINK_ENDED || now - m->t0 > WL_LINK_WAIT_MS) {
            format(line, sizeof line, "%s: %s", name, link == ARDOP_LINK_ENDED ? "no connection" : "not connected in time");
            session_end(m, WLX_FAILED, line);
            return;
        }
        if (link != ARDOP_LINK_UP)
            return;
        if (sbx_wl_config(SBX_WL_CLIENT, m->call, m->gw, m->grid, 0, 0)) {
            session_end(m, WLX_FAILED, "Bad gateway call");
            return;
        }
        sbx_wl_start(now);
        m->phase = PH_B2F;
        status_line(WLX_LOGIN, "Connected: logging in");
    }
    if (m->phase == PH_CMS) {
        while ((n = tcp_stream_read(b, sizeof b)) > 0)
            sbx_wlcms_rx(b, n);
        s = tcp_stream_state(&err);
        n = TCP_STREAM_RING - tcp_stream_unsent();
        if (s == TCPS_OPEN && n > 0 && (n = sbx_wlcms_tx(b, n < PUMP ? n : PUMP)) > 0)
            tcp_stream_write(b, n);
        idle = !tcp_stream_unsent();
        sbx_wlcms_tick(now, idle);
        events(m);
        /* the CMS closes the connection at the end: what came before it counted first */
        if (s != TCPS_OPEN && sbx_wlcms_state() < 3) {
            sbx_wlcms_link_lost();
            events(m);
        }
        s = sbx_wlcms_state();
        if (s == 2 && sbx_wl_state() >= 3)
            status_line(WLX_MAIL, sbx_wl_state() == 5 ? "Receiving" : "Sending");
        if (s >= 3 && idle) {
            if (s == 3) {
                format(line, sizeof line, "Done: %d sent, %d received", st.sent, st.received);
                session_end(m, WLX_DONE, line);
            } else {
                failed_line(m, line, sizeof line);
                session_end(m, WLX_FAILED, line);
            }
            return;
        }
    } else if (m->phase == PH_B2F) {
        while ((n = ota_read(m, b, sizeof b)) > 0)
            sbx_wl_rx(b, n);
        link = ota_link(m, &idle);
        /* what the stream did not take waits here: B2F's bytes are never dropped */
        if (link == ARDOP_LINK_UP && !m->pend_n && (n = sbx_wl_tx(m->pend, sizeof m->pend)) > 0)
            m->pend_n = n;
        if (link == ARDOP_LINK_UP && m->pend_n) {
            n = ota_write(m, m->pend, m->pend_n);
            memmove(m->pend, m->pend + n, (size_t)(m->pend_n - n));
            m->pend_n -= n;
        }
        idle = idle && !m->pend_n;
        sbx_wl_tick(now, idle);
        events(m);
        if (link != ARDOP_LINK_UP && sbx_wl_state() < 6) {
            sbx_wl_link_lost();
            events(m);
        }
        s = sbx_wl_state();
        if (s >= 6 && (idle || link != ARDOP_LINK_UP)) {
            if (s == 6) {
                format(line, sizeof line, "Done: %d sent, %d received", st.sent, st.received);
                session_end(m, WLX_DONE, line);
            } else {
                failed_line(m, line, sizeof line);
                session_end(m, WLX_FAILED, line);
            }
            return;
        }
    }
    {
        uint32_t done = 0, total = 0;

        sbx_wl_progress(&done, &total);
        taskENTER_CRITICAL();
        st.done = done;
        st.total = total;
        taskEXIT_CRITICAL();
    }
}

static void session_stop(struct mem *m)
{
    if (m->phase == PH_CMS)
        sbx_wlcms_link_lost();
    else if (m->phase == PH_B2F)
        sbx_wl_link_lost();
    if (m->phase != PH_NONE)
        session_end(m, WLX_FAILED, "Stopped");
}

/* ------------------------------------------------------------ the remote task */

static int run_job(struct mem *m, int j)
{
    switch (j) {
    case WLJ_LOAD:
        return job_load(m);
    case WLJ_READ:
        return job_read(m);
    case WLJ_COMPOSE:
        return job_compose(m);
    case WLJ_CATALOG:
        return job_catalog(m);
    case WLJ_DELETE:
        return job_delete(m);
    case WLJ_CONNECT:
        return job_connect(m);
    }
    return WLR_OK;
}

void wl_poll(void)
{
    struct mem *m = M;
    int j, r;

    if (!m)
        return;
    if (closing) {
        session_stop(m);
        in_free(m);
        taskENTER_CRITICAL();
        M = 0;
        memset(&st, 0, sizeof st);
        closing = 0;
        taskEXIT_CRITICAL();
        vPortFree(m);
        return;
    }
    if (stop) {
        stop = 0;
        session_stop(m);
    }
    if (m->phase != PH_NONE) {
        session_turn(m);
        return;
    }
    if (!(j = ask))
        return;
    r = run_job(m, j);
    if (j == WLJ_CONNECT && r == WLR_OK) {
        ask = 0;                        /* under way: session_turn ends it */
        return;
    }
    if (j == WLJ_LOAD && r == WLR_OK) {
        taskENTER_CRITICAL();
        st.loaded = 1;
        taskEXIT_CRITICAL();
    }
    counts();
    taskENTER_CRITICAL();
    st.job = WLJ_NONE;
    st.last_job = j;
    st.result = r;
    taskEXIT_CRITICAL();
    ask = 0;
}

/* ------------------------------------------------------------ the GUI task */

int wl_open(void)
{
    struct mem *m;

    if (M || closing || !heap_room(sizeof *m) || !(m = pvPortMalloc(sizeof *m)))
        return -1;
    memset(m, 0, sizeof *m);
    taskENTER_CRITICAL();
    memset(&st, 0, sizeof st);
    st.open = 1;
    st.job = WLJ_LOAD;
    M = m;
    ask = WLJ_LOAD;
    stop = 0;
    taskEXIT_CRITICAL();
    return 0;
}

void wl_close(void)
{
    char *t;

    taskENTER_CRITICAL();
    if (M)
        closing = 1;                    /* the remote task stops and frees at its turn */
    st.open = 0;
    t = text;
    text = 0;
    taskEXIT_CRITICAL();
    if (t)
        vPortFree(t);
}

void wl_status(struct wl_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int wl_row(int box, int i, struct wl_head *h, uint32_t *num)
{
    struct mem *m;
    int r = -1;

    taskENTER_CRITICAL();
    m = closing ? 0 : M;
    for (int k = 0; m && k < m->n; k++)
        if (m->e[k].box == box && i-- == 0) {
            *h = m->e[k].h;
            *num = m->e[k].num;
            r = 0;
            break;
        }
    taskEXIT_CRITICAL();
    return r;
}

/* the job's place free: 1 and the job marked under way */
static struct mem *claim(int j)
{
    struct mem *m;

    taskENTER_CRITICAL();
    m = M && !closing && !ask && st.job == WLJ_NONE && st.loaded ? M : 0;
    if (m)
        st.job = j;
    taskEXIT_CRITICAL();
    return m;
}

static int go(int j)
{
    __asm__ volatile("" ::: "memory");  /* the ask's fields in place first */
    ask = j;
    return 0;
}

int wl_ask_read(int box, uint32_t num)
{
    struct mem *m = claim(WLJ_READ);

    if (!m)
        return -1;
    m->q.box = box;
    m->q.num = num;
    return go(WLJ_READ);
}

int wl_ask_delete(int box, uint32_t num)
{
    struct mem *m = claim(WLJ_DELETE);

    if (!m)
        return -1;
    m->q.box = box;
    m->q.num = num;
    return go(WLJ_DELETE);
}

int wl_ask_compose(const char *to, const char *subject, const char *body, uint32_t utc)
{
    struct mem *m = claim(WLJ_COMPOSE);

    if (!m)
        return -1;
    format(m->q.to, sizeof m->q.to, "%s", to ? to : "");
    format(m->q.subject, sizeof m->q.subject, "%s", subject ? subject : "");
    m->q.body[0] = 0;
    if (body) {
        int n = 0;

        while (body[n] && n < WL_BODY_IN) {
            m->q.body[n] = body[n];
            n++;
        }
        m->q.body[n] = 0;
    }
    m->q.utc = utc;
    return go(WLJ_COMPOSE);
}

int wl_ask_catalog(uint32_t utc)
{
    struct mem *m = claim(WLJ_CATALOG);

    if (!m)
        return -1;
    m->q.utc = utc;
    return go(WLJ_CATALOG);
}

int wl_ask_connect(int route, const char *gateway)
{
    struct mem *m;

    if (route < 0 || route >= WL_ROUTES)
        return -1;
    if (!(m = claim(WLJ_CONNECT)))
        return -1;
    m->q.route = route;
    format(m->q.gw, sizeof m->q.gw, "%s", gateway ? gateway : "");
    return go(WLJ_CONNECT);
}

void wl_ask_stop(void)
{
    stop = 1;
}

char *wl_take_text(void)
{
    char *t;

    taskENTER_CRITICAL();
    t = text;
    text = 0;
    taskEXIT_CRITICAL();
    return t;
}

void wl_password_set(const char *pw)
{
    int n = 0;

    taskENTER_CRITICAL();
    while (pw && pw[n] && n < WL_PASS_MAX) {
        pass[n] = pw[n];
        n++;
    }
    pass[n] = 0;
    taskEXIT_CRITICAL();
    log_secret(LOG_SECRET_WLPASS, pass);
}

void wl_password_forget(void)
{
    taskENTER_CRITICAL();
    memset(pass, 0, sizeof pass);
    taskEXIT_CRITICAL();
    log_secret(LOG_SECRET_WLPASS, 0);
}

int wl_password_known(void)
{
    return pass[0] != 0;
}
