/* The Winlink gateway list on the radio: see wlgw_run.h */
#include "FreeRTOS.h"
#include "task.h"
#include "errors.h"
#include "fat.h"
#include "heap_room.h"
#include "lib.h"
#include "log.h"
#include "remote.h"
#include "sd_paths.h"
#include "tcp_stream.h"
#include "wl_cat.h"
#include "wl_cfg.h"
#include "wl_http.h"
#include "wl_run.h"
#include "wlgw_run.h"

#undef LOG_TAG
#define LOG_TAG "wlgw"

#define DATE 0x5D92                     /* 2026-12-18: the files' date */

/* a job's steps */
enum { S_IDLE, S_READ, S_NET_OPEN, S_NET, S_COPY, S_FAILED };

struct gmem {
    struct wl_cfg cfg;
    int cfg_loaded;
    /* the GUI's ask */
    struct {
        struct wlgw_query q;
        uint32_t utc, num, date;
        char key[WL_KEY_MAX + 1];
        int key_given, auto_refresh, hours;
    } a;
    /* the job */
    int step;
    uint32_t t0, fetched;
    int source;                         /* 1 web, 2 catalog: the header's byte 20 */
    struct fat_reader rd;
    uint32_t at, size;
    struct wl_http http;
    struct wl_cat cat;
    int import_bad;                     /* a card failure while records were written */
    /* records to the card, a cluster at a time (heap while writing) */
    uint8_t *chunk;
    uint32_t chunk_cap, chunk_n, records;
    struct fat_stream fs;
    uint32_t dir;
    uint8_t piece[WLGW_PIECE] __attribute__((aligned(4)));
    /* the answer */
    struct sbx_wlgw r[WLGW_N];
    char other[WLGW_OTHERS][SBX_WLGW_MODEM];
};

static struct gmem *volatile G;
static volatile int ask, stop, closing;
static struct wlgw_status st;
static uint32_t last_try;               /* RAM only: kept while the radio is on */

static uint32_t now_ms(void)
{
    return (uint32_t)(xTaskGetTickCount() * portTICK_PERIOD_MS);
}

static void line(const char *t)
{
    taskENTER_CRITICAL();
    format(st.line, sizeof st.line, "%s", t);
    taskEXIT_CRITICAL();
}

static int card_err(int r)
{
    return r == E_NOCARD ? WGR_NOCARD : r == E_NOFILE ? WGR_NOFILE : r == E_NOMEM ? WGR_NOMEM : WGR_CARD;
}

static void cfg_status(struct gmem *g)
{
    taskENTER_CRITICAL();
    st.key_set = g->cfg.key[0] != 0;
    st.auto_refresh = g->cfg.auto_refresh;
    st.hours = g->cfg.hours;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ WINLINK.TXT */

static int cfg_load(struct gmem *g)
{
    uint32_t dir, cl, size;
    int r;

    wl_cfg_default(&g->cfg);
    if (!ic705_dir)
        return WGR_NOCARD;
    if ((r = sdp_file_dir(SDF_WINLINK, &dir)))
        return card_err(r);
    r = fat_find_in(dir, WINLINK_FILE, 0, &cl, &size);
    if (r == E_NOFILE || (!r && !size))
        return WGR_OK;                  /* none yet: the defaults */
    if (r)
        return card_err(r);
    if (size > WL_CFG_TEXT_MAX)
        return WGR_BIG;
    if ((r = fat_load(cl, size, g->piece, sizeof g->piece)))
        return card_err(r);
    wl_cfg_parse((const char *)g->piece, (int)size, &g->cfg);
    memset(g->piece, 0, sizeof g->piece);   /* the key's copy */
    log_secret(LOG_SECRET_WLKEY, g->cfg.key);
    return WGR_OK;
}

static int cfg_save(struct gmem *g)
{
    struct wl_cfg c = g->cfg;
    uint32_t dir;
    int n, r;

    if (g->a.key_given) {
        if (g->a.key[0] && wl_key_ok(g->a.key))
            return WGR_NO_KEY;
        format(c.key, sizeof c.key, "%s", g->a.key);
    }
    c.auto_refresh = g->a.auto_refresh ? 1 : 0;
    if (g->a.hours >= WL_HOURS_MIN && g->a.hours <= WL_HOURS_MAX)
        c.hours = g->a.hours;
    memset(g->a.key, 0, sizeof g->a.key);
    if (!ic705_dir)
        return WGR_NOCARD;
    n = wl_cfg_format(&c, (char *)g->piece, sizeof g->piece);
    if (n < 0)
        return WGR_BIG;
    if ((r = sdp_file_dir(SDF_WINLINK, &dir)) || (r = fat_done(fat_write(dir, WINLINK_FILE, g->piece, (uint32_t)n, DATE, 0)))) {
        memset(g->piece, 0, sizeof g->piece);
        return card_err(r);
    }
    memset(g->piece, 0, sizeof g->piece);
    g->cfg = c;
    memset(&c, 0, sizeof c);
    log_secret(LOG_SECRET_WLKEY, g->cfg.key);
    cfg_status(g);
    return WGR_OK;
}

/* ------------------------------------------------------------ writing a list */

static void chunk_free(struct gmem *g)
{
    if (g->chunk)
        vPortFree(g->chunk);
    g->chunk = 0;
    g->chunk_n = 0;
}

static int out_begin(struct gmem *g)
{
    uint32_t clusters, cb;
    int r;

    fat_size(&clusters, &cb);
    if (!cb || cb > 64u * 1024u)
        cb = 64u * 1024u;
    g->chunk_cap = cb;
    g->chunk_n = 0;
    g->records = 0;
    g->import_bad = 0;
    memset(&g->fs, 0, sizeof g->fs);
    if ((r = sdp_file_dir(SDF_WLGW, &g->dir)))
        return card_err(r);
    if (!heap_room(cb) || !(g->chunk = pvPortMalloc(cb)))
        return WGR_NOMEM;
    return WGR_OK;
}

static void out_put(struct gmem *g, const uint8_t *d, uint32_t n)
{
    while (n && !g->import_bad) {
        uint32_t k = g->chunk_cap - g->chunk_n;

        if (k > n)
            k = n;
        memcpy(g->chunk + g->chunk_n, d, k);
        g->chunk_n += k;
        d += k;
        n -= k;
        if (g->chunk_n == g->chunk_cap) {
            if (fat_stream_add(&g->fs, g->chunk, g->chunk_n))
                g->import_bad = 1;      /* (cancelled already) */
            g->chunk_n = 0;
        }
    }
}

/* the part written so far, named @name (replacing one of the name) */
static int out_end(struct gmem *g, const char *name)
{
    int r = 0;

    if (g->import_bad)
        return WGR_CARD;
    if (g->chunk_n && (r = fat_stream_add(&g->fs, g->chunk, g->chunk_n)))
        return card_err(r);
    g->chunk_n = 0;
    if (!g->fs.size)
        return WGR_EMPTY;
    if ((r = fat_done(fat_stream_end(&g->fs, g->dir, name, DATE, 0))))
        return card_err(r);
    return WGR_OK;
}

static void out_cancel(struct gmem *g)
{
    if (g->fs.first)
        fat_stream_cancel(&g->fs);
    memset(&g->fs, 0, sizeof g->fs);
    chunk_free(g);
}

/* the library's records, as they come */
static void emit(void *ctx, const uint8_t *rec, int len)
{
    struct gmem *g = ctx;

    out_put(g, rec, (uint32_t)len);
    g->records++;
}

static void feed(struct gmem *g, const uint8_t *d, int n)
{
    if (sbx_wlgw_import_feed(d, n, emit, g) < 0)
        g->import_bad = 2;
    taskENTER_CRITICAL();
    st.bytes += (uint32_t)n;
    taskEXIT_CRITICAL();
}

static void http_body(void *ctx, const uint8_t *d, int n)
{
    feed(ctx, d, n);
}

static void cat_json(void *ctx, const char *json, int n)
{
    feed(ctx, (const uint8_t *)json, n);
}

static void cat_text(const char *t, int n, void *ctx)
{
    struct gmem *g = ctx;

    wl_cat_feed(&g->cat, t, n);
}

/* the records read: WLGW.TMP written; then WLGW.BIN made from it, the
 * header first. A step of the job: WGR_OK when done, -1 not yet */
static int import_end(struct gmem *g)
{
    uint8_t head[SBX_WLGW_HEADER_LEN];
    char t[80];
    int gw = 0, dropped = 0, n, r;
    uint32_t cl, size;

    if (g->import_bad == 2) {
        out_cancel(g);
        sbx_wlgw_api_error(t, sizeof t);
        if (t[0])
            line(t);
        return WGR_BAD_FILE;
    }
    n = sbx_wlgw_import_finish(g->fetched, head, &gw, &dropped);
    if (n < 0) {
        out_cancel(g);
        if (n == -3) {
            sbx_wlgw_api_error(t, sizeof t);
            line(t);
            return WGR_API;
        }
        return n == -2 ? WGR_EMPTY : WGR_BAD_FILE;
    }
    if (!n) {
        out_cancel(g);
        return WGR_EMPTY;
    }
    if ((r = out_end(g, WLGW_TMP))) {
        out_cancel(g);
        return r;
    }
    /* the header's source: 1 the web API (the library's), 2 a catalog reply */
    if (g->source == 2) {
        uint32_t c;

        head[20] = 2;
        c = crc32(head, 28);
        head[28] = (uint8_t)c, head[29] = (uint8_t)(c >> 8), head[30] = (uint8_t)(c >> 16), head[31] = (uint8_t)(c >> 24);
    }
    /* WLGW.BIN: the header, then WLGW.TMP's records */
    memset(&g->fs, 0, sizeof g->fs);
    g->chunk_n = 0;
    out_put(g, head, sizeof head);
    if ((r = fat_find_in(g->dir, WLGW_TMP, 0, &cl, &size))) {
        out_cancel(g);
        return card_err(r);
    }
    fat_reader_open(&g->rd, cl, size);
    g->at = 0;
    g->size = size;
    g->step = S_COPY;
    taskENTER_CRITICAL();
    st.gateways = gw;
    st.dropped = dropped;
    taskEXIT_CRITICAL();
    return -1;
}

/* WLGW.TMP into WLGW.BIN, a piece a turn: WGR_OK done, -1 not yet */
static int copy_step(struct gmem *g)
{
    uint32_t n = g->size - g->at;
    int r;

    if (n > WLGW_PIECE)
        n = WLGW_PIECE;
    if (n) {
        if ((r = fat_read_at(&g->rd, g->at, g->piece, n))) {
            out_cancel(g);
            return card_err(r);
        }
        out_put(g, g->piece, n);
        g->at += n;
        return -1;
    }
    r = out_end(g, WLGW_FILE);
    chunk_free(g);
    if (r) {
        out_cancel(g);
        return r;
    }
    fat_delete(g->dir, WLGW_TMP);
    LOGI("gateway list written: %u channels", (unsigned)g->records);
    return WGR_OK;
}

/* ------------------------------------------------------------ the jobs */

static int start_read(struct gmem *g, int f_kind_file, const char *name)
{
    uint32_t dir, cl, size;
    int r;

    (void)f_kind_file;
    if (!ic705_dir)
        return WGR_NOCARD;
    if ((r = sdp_file_dir(SDF_WLGW, &dir)) || (r = fat_find_in(dir, name, 0, &cl, &size)))
        return card_err(r);
    if (!size)
        return WGR_NOFILE;
    fat_reader_open(&g->rd, cl, size);
    g->at = 0;
    g->size = size;
    g->step = S_READ;
    return -1;
}

static int job_query_start(struct gmem *g)
{
    const struct wlgw_query *q = &g->a.q;

    if (sbx_wlgw_query_begin(q->lat_e7, q->lon_e7, q->max_km, q->band_mask, q->family_mask, q->now_unix,
                             q->max_age_s, q->public_only))
        return WGR_NO_POS;
    sbx_wlgw_query_modem(q->modem);
    taskENTER_CRITICAL();
    st.n = st.others = 0;
    taskEXIT_CRITICAL();
    return start_read(g, SDF_WLGW, WLGW_FILE);
}

static int job_query_end(struct gmem *g)
{
    uint32_t fetched = 0;
    int total = 0, n = sbx_wlgw_query_finish(&fetched, &total), k = 0, o = 0;
    uint8_t src = 0;

    if (n < 0)
        return WGR_BAD_FILE;
    for (int i = 0; i < n && i < WLGW_N; i++)
        if (!sbx_wlgw_get(i, &g->r[k]))
            k++;
    while (o < WLGW_OTHERS && sbx_wlgw_query_other(o, g->other[o], sizeof g->other[o]) > 0)
        o++;
    /* the header's source byte, for the page (the list's first sector is read again) */
    if (!fat_read_at(&g->rd, 0, g->piece, SBX_WLGW_HEADER_LEN))
        src = g->piece[20];
    taskENTER_CRITICAL();
    st.n = k;
    st.others = o;
    st.have_list = 1;
    st.fetched = fetched;
    st.total = total;
    st.source = src;
    taskEXIT_CRITICAL();
    return WGR_OK;
}

static int job_import_start(struct gmem *g, int src)
{
    int r;

    if (!ic705_dir)
        return WGR_NOCARD;
    g->fetched = g->a.utc;
    g->source = src;
    sbx_wlgw_import_begin();
    if ((r = out_begin(g))) {
        chunk_free(g);
        return r;
    }
    return -1;
}

static int job_import_file(struct gmem *g)
{
    int r = job_import_start(g, 1);
    uint32_t dir, cl, size;

    if (r != -1)
        return r;
    if ((r = fat_find_in(g->dir, WLGW_IMPORT, 0, &cl, &size)) || !size) {
        chunk_free(g);
        return r ? card_err(r) : WGR_NOFILE;
    }
    if (size > WLGW_FILE_MAX) {
        chunk_free(g);
        return WGR_BIG;
    }
    (void)dir;
    fat_reader_open(&g->rd, cl, size);
    g->at = 0;
    g->size = size;
    g->step = S_READ;
    return -1;
}

static int job_catalog(struct gmem *g)
{
    int r;

    g->a.utc = g->a.date;               /* the list as old as the reply */
    if ((r = job_import_start(g, 2)) != -1)
        return r;
    wl_cat_begin(&g->cat, "Pactor", cat_json, g);
    r = wl_body_of(g->a.num, cat_text, g);
    if (r) {
        out_cancel(g);
        return r == WLR_NOMEM ? WGR_NOMEM : r == WLR_NOCARD ? WGR_NOCARD : WGR_NOFILE;
    }
    if (!wl_cat_end(&g->cat)) {
        out_cancel(g);
        line("No gateway found in that message");
        return WGR_EMPTY;
    }
    return import_end(g);
}

static int job_refresh_start(struct gmem *g)
{
    int r;

    if (!g->cfg.key[0])
        return WGR_NO_KEY;
    if (!g->a.utc)
        return WGR_NO_CLOCK;            /* the certificate's dates need the time */
    last_try = g->a.utc;
    taskENTER_CRITICAL();
    st.last_try = last_try;
    taskEXIT_CRITICAL();
    if ((r = job_import_start(g, 1)) != -1)
        return r;
    if (tcp_stream_open(WL_API_HOST, WL_API_PORT, 1, g->a.utc)) {
        out_cancel(g);
        return WGR_NOMEM;
    }
    wl_http_begin(&g->http);
    g->t0 = now_ms();
    g->step = S_NET_OPEN;
    line("Connecting to the Winlink API (HTTPS)");
    return -1;
}

/* the web answer, a turn at a time: WGR_* done, -1 not yet */
static int net_step(struct gmem *g)
{
    int err = 0, s = tcp_stream_state(&err), n;
    char t[80];

    if (now_ms() - g->t0 > WLGW_NET_MS) {
        tcp_stream_close();
        out_cancel(g);
        line("Timed out");
        return WGR_NET;
    }
    if (g->step == S_NET_OPEN) {
        if (s == TCPS_OPENING)
            return -1;
        if (s != TCPS_OPEN) {
            tcp_stream_close();
            out_cancel(g);
            format(t, sizeof t, "Wi-Fi: %s", tcp_stream_name(s));
            line(t);
            return WGR_NET;
        }
        /* the request, the key in it, written and the copy cleared */
        n = wl_http_status_request((char *)g->piece, sizeof g->piece, g->cfg.key);
        if (n < 0 || tcp_stream_write(g->piece, n) != n) {
            memset(g->piece, 0, sizeof g->piece);
            tcp_stream_close();
            out_cancel(g);
            return n < 0 ? WGR_NO_KEY : WGR_NET;
        }
        memset(g->piece, 0, sizeof g->piece);
        g->step = S_NET;
        line("Downloading the gateway list");
        return -1;
    }
    while ((n = tcp_stream_read(g->piece, 2048)) > 0) {
        wl_http_feed(&g->http, g->piece, n, http_body, g);
        g->t0 = now_ms();               /* still coming: the time-out from the last bytes */
    }
    if (s == TCPS_OPEN && g->http.state != WLH_DONE && g->http.state != WLH_ERROR)
        return -1;
    tcp_stream_close();
    if (wl_http_end(&g->http) || (s != TCPS_OPEN && s != TCPS_CLOSED)) {
        out_cancel(g);
        if (g->http.status && g->http.status != 200)
            format(t, sizeof t, "The server answered %d", g->http.status);
        else
            format(t, sizeof t, "%s", s != TCPS_OPEN && s != TCPS_CLOSED ? tcp_stream_name(s) : "Answer cut short");
        line(t);
        return s != TCPS_OPEN && s != TCPS_CLOSED ? WGR_NET : WGR_HTTP;
    }
    return import_end(g);
}

/* a piece of the file a turn: to the query or the import */
static int read_step(struct gmem *g, int job)
{
    uint32_t n = g->size - g->at;
    int r;

    if (n > WLGW_PIECE)
        n = WLGW_PIECE;
    if (!n)
        return job == WG_QUERY ? job_query_end(g) : import_end(g);
    if ((r = fat_read_at(&g->rd, g->at, g->piece, n))) {
        if (job != WG_QUERY)
            out_cancel(g);
        return card_err(r);
    }
    if (job == WG_QUERY) {
        if (sbx_wlgw_query_feed(g->piece, (int)n) < 0)
            return WGR_BAD_FILE;
    } else {
        feed(g, g->piece, (int)n);
    }
    g->at += n;
    return -1;
}

static int job_start(struct gmem *g, int j)
{
    taskENTER_CRITICAL();
    st.bytes = 0;
    taskEXIT_CRITICAL();
    switch (j) {
    case WG_LOAD:
        return cfg_load(g);
    case WG_SAVE:
        return cfg_save(g);
    case WG_QUERY:
        return job_query_start(g);
    case WG_REFRESH:
        return job_refresh_start(g);
    case WG_IMPORT:
        return job_import_file(g);
    case WG_CATALOG:
        return job_catalog(g);
    }
    return WGR_OK;
}

static int job_step(struct gmem *g, int j)
{
    if (g->step == S_COPY)
        return copy_step(g);
    if (g->step == S_NET_OPEN || g->step == S_NET)
        return net_step(g);
    return read_step(g, j);
}

static void job_done(struct gmem *g, int j, int r)
{
    static const char *const what[] = {
        "Done", "No card", "Card error", HEAP_NO_ROOM, "No list (REFRESH or IMPORT)", "Not a gateway list",
        "No Winlink API key (KEY)", "No GPS time yet", "No position (GPS or grid)", "Network error",
        "The server's answer was not usable", "The API said no", "No gateway in it", "Too big", "Stopped",
    };

    g->step = S_IDLE;
    if (j == WG_LOAD)
        cfg_status(g);
    taskENTER_CRITICAL();
    st.job = WG_NONE;
    st.last_job = j;
    st.result = r;
    if (j == WG_QUERY)
        st.queried = 1;
    if ((r != WGR_NET && r != WGR_API && r != WGR_HTTP) || !st.line[0])
        format(st.line, sizeof st.line, "%s", (unsigned)r < sizeof what / sizeof what[0] ? what[r] : "?");
    taskEXIT_CRITICAL();
    ask = 0;
}

void wlgw_poll(void)
{
    struct gmem *g = G;
    int j, r;

    if (!g)
        return;
    j = ask;
    if (closing || (stop && j)) {
        if (g->step == S_NET_OPEN || g->step == S_NET)
            tcp_stream_close();
        out_cancel(g);
        if (!closing) {
            stop = 0;
            job_done(g, j, WGR_STOPPED);
            return;
        }
        taskENTER_CRITICAL();
        G = 0;
        st.open = 0;
        st.job = WG_NONE;
        closing = 0;
        taskEXIT_CRITICAL();
        memset(&g->cfg, 0, sizeof g->cfg);
        vPortFree(g);
        ask = 0;
        return;
    }
    stop = 0;
    if (!j)
        return;
    if (g->step == S_IDLE) {
        if (j != WG_LOAD && j != WG_SAVE)
            line("");
        r = job_start(g, j);
    } else {
        r = job_step(g, j);
    }
    if (r != -1)
        job_done(g, j, r);
}

/* ------------------------------------------------------------ the GUI task */

int wlgw_open(void)
{
    struct gmem *g;

    if (G || closing || !heap_room(sizeof *g) || !(g = pvPortMalloc(sizeof *g)))
        return -1;
    memset(g, 0, sizeof *g);
    wl_cfg_default(&g->cfg);
    taskENTER_CRITICAL();
    memset(&st, 0, sizeof st);
    st.open = 1;
    st.job = WG_LOAD;
    st.hours = WL_HOURS_DEFAULT;
    st.last_try = last_try;
    G = g;
    ask = WG_LOAD;
    taskEXIT_CRITICAL();
    return 0;
}

void wlgw_close(void)
{
    taskENTER_CRITICAL();
    if (G)
        closing = 1;
    taskEXIT_CRITICAL();
}

void wlgw_status(struct wlgw_status *s)
{
    taskENTER_CRITICAL();
    *s = st;
    taskEXIT_CRITICAL();
}

int wlgw_get(int i, struct sbx_wlgw *out)
{
    int r = -1;

    taskENTER_CRITICAL();
    if (G && !closing && st.job != WG_QUERY && i >= 0 && i < st.n) {
        *out = G->r[i];
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int wlgw_other(int i, char name[SBX_WLGW_MODEM])
{
    int r = -1;

    taskENTER_CRITICAL();
    if (G && !closing && st.job != WG_QUERY && i >= 0 && i < st.others) {
        memcpy(name, G->other[i], SBX_WLGW_MODEM);
        r = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

static struct gmem *claim(int j)
{
    struct gmem *g;

    taskENTER_CRITICAL();
    g = G && !closing && !ask && st.job == WG_NONE ? G : 0;
    if (g)
        st.job = j;
    taskEXIT_CRITICAL();
    return g;
}

static int go(int j)
{
    __asm__ volatile("" ::: "memory");
    ask = j;
    return 0;
}

int wlgw_ask_query(const struct wlgw_query *q)
{
    struct gmem *g = claim(WG_QUERY);

    if (!g)
        return -1;
    g->a.q = *q;
    return go(WG_QUERY);
}

int wlgw_ask_refresh(uint32_t utc)
{
    struct gmem *g = claim(WG_REFRESH);

    if (!g)
        return -1;
    g->a.utc = utc;
    return go(WG_REFRESH);
}

int wlgw_ask_import(uint32_t utc)
{
    struct gmem *g = claim(WG_IMPORT);

    if (!g)
        return -1;
    g->a.utc = utc;
    return go(WG_IMPORT);
}

int wlgw_ask_catalog(uint32_t num, uint32_t date)
{
    struct gmem *g = claim(WG_CATALOG);

    if (!g)
        return -1;
    g->a.num = num;
    g->a.date = date;
    return go(WG_CATALOG);
}

int wlgw_ask_save(const char *key, int auto_refresh, int hours)
{
    struct gmem *g = claim(WG_SAVE);

    if (!g)
        return -1;
    g->a.key_given = key != 0;
    format(g->a.key, sizeof g->a.key, "%s", key ? key : "");
    g->a.auto_refresh = auto_refresh;
    g->a.hours = hours;
    return go(WG_SAVE);
}

void wlgw_ask_stop(void)
{
    stop = 1;
}

int wlgw_due(const struct wlgw_status *s, uint32_t now, int wifi_up)
{
    uint32_t gap;

    if (!s->open || !s->queried || !s->auto_refresh || !s->key_set || !wifi_up || !now || s->job != WG_NONE)
        return 0;
    gap = (uint32_t)(s->hours >= WL_HOURS_MIN && s->hours <= WL_HOURS_MAX ? s->hours : WL_HOURS_DEFAULT) * 3600u;
    if (s->last_try && now - s->last_try < gap)
        return 0;                       /* at most one try in REFRESH_HOURS */
    return !s->fetched || now < s->fetched || now - s->fetched >= gap;
}
