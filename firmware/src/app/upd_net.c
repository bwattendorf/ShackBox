/* The online update's Wi-Fi transport: see upd_net.h */
#include "FreeRTOS.h"
#include "heap_room.h"
#include "https_get.h"
#include "lib.h"
#include "tcp_stream.h"
#include "upd_net.h"

void upd_net_init(struct upd_net *n, int channel, uint32_t utc, uint32_t (*now_ms)(void), void (*nap)(void))
{
    memset(n, 0, sizeof *n);
    n->channel = channel;
    n->utc = utc;
    n->now_ms = now_ms;
    n->nap = nap;
}

static int net_fail(struct upd_net *n, int err)
{
    n->code = 0;
    n->addr = err == UPN_REFUSED || err == UPN_TIMEOUT || err == UPN_TLS ? tcp_stream_address() : 0;
    if (err == UPN_NO_HOST || err == UPN_REFUSED || err == UPN_TLS || err == UPN_LOST)
        tcp_stream_state(&n->code);
    if (n->open)
        tcp_stream_close();
    n->open = 0;
    n->err = err;
    return -1;
}

/* the connection's failure as ours */
static int net_err(enum tcp_stream_state s)
{
    switch (s) {
    case TCPS_NO_NET:
        return UPN_NO_WIFI;
    case TCPS_NO_HOST:
        return UPN_NO_HOST;
    case TCPS_NO_SOCKET:
    case TCPS_REFUSED:
        return UPN_REFUSED;
    case TCPS_NOT_VERIFIED:
        return UPN_TLS;
    case TCPS_TIMEOUT:
        return UPN_TIMEOUT;
    case TCPS_NO_MEM:
        return UPN_NO_MEM;
    default:
        return UPN_LOST;
    }
}

/* the first @n bytes of @a and @b the same, case aside (ASCII) */
static int same_head(const char *a, const char *b, unsigned n)
{
    for (unsigned i = 0; i < n; i++) {
        char x = a[i] >= 'A' && a[i] <= 'Z' ? (char)(a[i] + 32) : a[i];
        char y = b[i] >= 'A' && b[i] <= 'Z' ? (char)(b[i] + 32) : b[i];

        if (x != y)
            return 0;
        if (!x)
            return 1;
    }
    return 1;
}

/* 1 if the header line @name (case-insensitive) is in the first @hn bytes,
 * its value (after ':' and spaces) into @val (@room bytes, NUL-ended) */
static int header(const char *h, int hn, const char *name, char *val, int room)
{
    int nl = (int)strlen(name);

    for (int i = 0; i + nl < hn; i++) {
        if (i && h[i - 1] != '\n')
            continue;
        if (!same_head(h + i, name, (unsigned)nl) || h[i + nl] != ':')
            continue;
        i += nl + 1;
        while (i < hn && h[i] == ' ')
            i++;
        {
            int k = 0;

            while (i < hn && h[i] != '\r' && h[i] != '\n' && k < room - 1)
                val[k++] = h[i++];
            val[k] = 0;
        }
        return 1;
    }
    return 0;
}

/* where a redirect's Location goes, if it stays on our host: the path into
 * n->path; 0, or -1 another host (or not a URL we take) */
static int redirect_to(struct upd_net *n, const char *loc)
{
    static const char https[] = "https://" UPD_NET_HOST;
    const char *p = loc;

    if (same_head(loc, https, sizeof https - 1)) {
        p = loc + sizeof https - 1;
        if (!strncmp(p, ":443", 4))
            p += 4;
        if (*p != '/')
            return -1;                  /* shackbox.app.example.org, or no path */
    }
    if (*p != '/' || p[1] == '/' || strlen(p) >= sizeof n->path)
        return -1;                      /* another host, "//host/...", or too long */
    for (const char *q = p; *q; q++)
        if ((unsigned char)*q <= ' ' || *q == 0x7f)
            return -1;
    memmove(n->path, p, strlen(p) + 1);
    return 0;
}

/* wait for the connection: 0 open, else the failure */
static int wait_open(struct upd_net *n)
{
    uint32_t t0 = n->now_ms();

    for (;;) {
        enum tcp_stream_state s = tcp_stream_state(0);

        if (s == TCPS_OPEN)
            return 0;
        if (s != TCPS_OPENING)
            return net_fail(n, net_err(s));
        if (n->now_ms() - t0 > UPD_NET_OPEN_MS)
            return net_fail(n, UPN_TIMEOUT);
        n->nap();
    }
}

static int send_all(struct upd_net *n, const char *req, int len)
{
    uint32_t t0 = n->now_ms();
    int sent = 0;

    while (sent < len) {
        int k;

        if (tcp_stream_state(0) != TCPS_OPEN)
            return net_fail(n, net_err(tcp_stream_state(0)));
        k = tcp_stream_write((const uint8_t *)req + sent, len - sent);
        if (k > 0) {
            sent += k;
            t0 = n->now_ms();
            continue;
        }
        if (n->now_ms() - t0 > UPD_NET_QUIET_MS)
            return net_fail(n, UPN_TIMEOUT);
        n->nap();
    }
    return 0;
}

/* the status line and headers into n->head: the body's offset, or -1 */
static int read_head(struct upd_net *n)
{
    uint32_t t0 = n->now_ms();
    int closed = 0;

    n->head_n = 0;
    for (;;) {
        int k = tcp_stream_read(n->head + n->head_n, (int)sizeof n->head - 1 - n->head_n), off;
        enum tcp_stream_state s;

        if (k > 0) {
            n->head_n += k;
            n->head[n->head_n] = 0;
            t0 = n->now_ms();
            if ((off = https_get_body_offset((const char *)n->head, n->head_n)) >= 0)
                return off;
            if (n->head_n >= (int)sizeof n->head - 1)
                return net_fail(n, UPN_BAD_ANSWER);
            continue;
        }
        s = tcp_stream_state(0);
        if (s == TCPS_CLOSED && !closed) {      /* its last bytes may have come since the read: once more */
            closed = 1;
            continue;
        }
        if (s == TCPS_CLOSED)           /* closed before the headers ended */
            return net_fail(n, n->head_n ? UPN_BAD_ANSWER : UPN_LOST);
        if (s != TCPS_OPEN)
            return net_fail(n, net_err(s));
        if (n->now_ms() - t0 > UPD_NET_QUIET_MS)
            return net_fail(n, UPN_TIMEOUT);
        n->nap();
    }
}

/* GET n->path; the answer's body ready to read (at most @max bytes, @exact
 * its Content-Length if one is sent): 0, or -1 (n->err) */
static int get(struct upd_net *n, uint32_t max, int exact)
{
    for (int hops = 0;; hops++) {
        char req[UPD_NET_PATH_MAX + 200], val[UPD_NET_PATH_MAX + 32], range[40];
        int len, off, st;
        int32_t cl;

        if (n->open)
            tcp_stream_close();
        n->open = 0;
        n->http = 0;
        {   /* refused though idle: the Wi-Fi task still holds the last link's
               rings (closed just now, for the last file or a redirect) and
               gives them back at its next turn; or another page's link */
            uint32_t t0 = n->now_ms();

            while (tcp_stream_open(UPD_NET_HOST, 443, TCP_STREAM_TLS_UNCHECKED, n->utc)) {
                if (tcp_stream_state(0) == TCPS_NO_MEM)
                    return net_fail(n, UPN_NO_MEM);
                if (n->now_ms() - t0 > UPD_NET_REOPEN_MS)
                    return net_fail(n, UPN_BUSY);
                n->nap();
            }
        }
        n->open = 1;
        if (wait_open(n))
            return -1;
        n->unchecked = !tcp_stream_checked();
        range[0] = 0;
        if (n->from)
            format(range, sizeof range, "Range: bytes=%u-\r\n", (unsigned)n->from);
        len = format(req, sizeof req,
                     "GET %s HTTP/1.0\r\nHost: " UPD_NET_HOST "\r\nUser-Agent: ShackBox\r\n"
                     "Accept-Encoding: identity\r\n%sConnection: close\r\n\r\n", n->path, range);
        if (len <= 0 || len >= (int)sizeof req - 1)
            return net_fail(n, UPN_BAD_ANSWER);
        if (send_all(n, req, len) || (off = read_head(n)) < 0)
            return -1;
        st = https_get_status((const char *)n->head, off);
        n->http = st;
        if (st == 301 || st == 302 || st == 303 || st == 307 || st == 308) {
            if (hops >= UPD_NET_REDIRECTS || !header((const char *)n->head, off, "Location", val, sizeof val) ||
                redirect_to(n, val))
                return net_fail(n, UPN_REDIRECT);
            continue;
        }
        if (st == 206 && n->from) {     /* the rest: from our byte, of a file of our size, or not taken */
            format(range, sizeof range, "bytes %u-%u/%u", (unsigned)n->from, (unsigned)n->size - 1, (unsigned)n->size);
            if (!header((const char *)n->head, off, "Content-Range", val, sizeof val) || strcmp(val, range))
                return net_fail(n, UPN_BAD_ANSWER);
        } else if (st == 200 && n->from) {
            return net_fail(n, UPN_BAD_ANSWER);     /* from the start again: not what the planner needs next */
        } else if (st != 200)
            return net_fail(n, st < 0 ? UPN_BAD_ANSWER : UPN_HTTP);
        if (header((const char *)n->head, off, "Transfer-Encoding", val, sizeof val))
            return net_fail(n, UPN_BAD_ANSWER);     /* chunked to an HTTP/1.0 request: not ours */
        cl = https_get_content_length((const char *)n->head, off, (int32_t)max + 1);
        if (cl > (int32_t)max)
            return net_fail(n, exact ? UPN_SIZE : UPN_TOO_BIG);
        if (exact && cl >= 0 && cl != (int32_t)max)
            return net_fail(n, UPN_SIZE);
        n->left = cl;
        n->carry_at = off;
        n->got = n->from;
        n->err = UPN_OK;
        return 0;
    }
}

static int read_some(struct upd_net *n, uint8_t *buf, uint32_t room)
{
    uint32_t t0;

    if (!n->open)
        return n->err ? -1 : 0;
    if (n->left >= 0 && room > (uint32_t)n->left)
        room = (uint32_t)n->left;
    if (n->left == 0) {
        tcp_stream_close();
        n->open = 0;
        return 0;
    }
    if (!room)
        return net_fail(n, UPN_BAD_ANSWER);
    if (n->carry_at < n->head_n) {      /* the body's start, read with the headers */
        uint32_t k = (uint32_t)(n->head_n - n->carry_at);

        if (k > room)
            k = room;
        memcpy(buf, n->head + n->carry_at, k);
        n->carry_at += (int)k;
        room = k;
        goto took;
    }
    t0 = n->now_ms();
    for (;;) {
        int k = tcp_stream_read(buf, (int)(room > 0x7fffffffu ? 0x7fffffff : room));
        enum tcp_stream_state s;

        if (k > 0) {
            room = (uint32_t)k;
            goto took;
        }
        s = tcp_stream_state(0);
        /* the Wi-Fi task may have put the last bytes there and ended the
           link between the read and the state: what came is taken first */
        if (s != TCPS_OPEN && (k = tcp_stream_read(buf, (int)(room > 0x7fffffffu ? 0x7fffffff : room))) > 0) {
            room = (uint32_t)k;
            goto took;
        }
        if (s == TCPS_CLOSED) {         /* the server closed and all it sent is read */
            if (n->left > 0)
                return net_fail(n, UPN_SHORT);
            tcp_stream_close();
            n->open = 0;
            return 0;
        }
        if (s != TCPS_OPEN)
            return net_fail(n, net_err(s));     /* Wi-Fi or the connection lost */
        if (n->now_ms() - t0 > UPD_NET_QUIET_MS)
            return net_fail(n, UPN_TIMEOUT);
        n->nap();
    }
took:
    if (n->left > 0)
        n->left -= (int32_t)room;
    n->got += room;
    if (!n->z)
        n->got_all += room;
    return (int)room;
}

/* a failure that may pass by itself */
static int passing(int err)
{
    return err == UPN_REFUSED || err == UPN_TIMEOUT || err == UPN_LOST || err == UPN_NO_HOST || err == UPN_SHORT;
}

/* ask for the open file, or what is still to come of it after a cut, until
 * an answer or UPD_NET_TRIES: 0, or -1 with the last reason */
static int ask(struct upd_net *n)
{
    for (;;) {
        n->from = n->got;
        n->tries++;
        if (!get(n, n->size - n->from, n->sized))
            return 0;
        if (n->tries >= UPD_NET_TRIES || !passing(n->err))
            return -1;
        for (uint32_t t0 = n->now_ms(); n->now_ms() - t0 < UPD_NET_AGAIN_MS;)
            n->nap();
    }
}

/* the file's bytes as the server has them */
static int read_raw(struct upd_net *n, uint8_t *buf, uint32_t room)
{
    for (;;) {
        int k = read_some(n, buf, room);

        if (k >= 0 || !n->size || n->got >= n->size || n->tries >= UPD_NET_TRIES || !passing(n->err) || ask(n))
            return k;
    }
}

static int next_in(void *ctx)
{
    struct upd_net *n = ctx;

    if (n->z->in_at >= n->z->in_n) {
        n->z->in_at = 0;
        n->z->in_n = read_raw(n, n->z->in, sizeof n->z->in);
        if (n->z->in_n <= 0) {
            if (!n->z->in_n)
                net_fail(n, UPN_BAD_ANSWER);    /* it ends before what is packed does */
            n->z->in_n = 0;
            return -1;
        }
    }
    return n->z->in[n->z->in_at++];
}

int upd_net_read(void *ctx, uint8_t *buf, uint32_t room)
{
    struct upd_net *n = ctx;
    int k;

    if (!n->z)
        return read_raw(n, buf, room);
    k = inflate_read(&n->z->f, buf, room);
    if (k > 0)
        n->got_all += (uint32_t)k;      /* what it unpacks to: the manifest's sizes */
    return k == INF_BAD ? net_fail(n, UPN_BAD_ANSWER) : k < 0 ? -1 : k;
}

void upd_net_close(void *ctx)
{
    struct upd_net *n = ctx;

    if (n->open)
        tcp_stream_close();
    n->open = 0;
    if (n->z)
        vPortFree(n->z);
    n->z = 0;
}

static void folder(const struct upd_net *n, char *out, int room, const char *file)
{
    format(out, room, UPD_NET_DIR "%s/%s", n->channel == UPD_NET_TEST ? "test" : n->channel ? "beta" : "release", file);
}

static int manifest_once(struct upd_net *n, uint8_t *buf, uint32_t room, uint32_t *len)
{
    uint32_t have = 0;

    if (get(n, room, 0))
        return -1;
    for (;;) {
        uint8_t extra;
        int k = upd_net_read(n, have < room ? buf + have : &extra, have < room ? room - have : 1);

        if (k < 0)
            return -1;
        if (k == 0)
            break;
        if (have >= room)
            return net_fail(n, UPN_TOO_BIG);     /* more than the room (no Content-Length said so) */
        have += (uint32_t)k;
    }
    upd_net_close(n);
    if (!have)
        return net_fail(n, UPN_SHORT);
    *len = have;
    return 0;
}

/* As a file, asked for again when its connection fails: each new try goes to
 * another of shackbox.app's addresses (wifi/tcp_stream.c). One address that
 * a network blocks made every CHECK fail (#248) */
int upd_net_manifest(void *ctx, uint8_t *buf, uint32_t room, uint32_t *len)
{
    struct upd_net *n = ctx;
    uint32_t start = n->now_ms();
    int r;

    *len = 0;
    for (int tries = 1;; tries++) {
        folder(n, n->path, sizeof n->path, UPD_NET_MANIFEST);   /* a redirect changed it */
        upd_net_close(n);
        n->size = n->from = 0;
        r = manifest_once(n, buf, room, len);
        n->got_all = 0;                 /* progress counts the files only */
        if (!r || tries >= UPD_NET_TRIES || !passing(n->err) || n->now_ms() - start >= UPD_NET_CHECK_MS)
            return r;
        for (uint32_t t0 = n->now_ms(); n->now_ms() - t0 < UPD_NET_AGAIN_MS;)
            n->nap();
    }
}

int upd_net_open(void *ctx, uint32_t index, const char *card_path, uint32_t size)
{
    struct upd_net *n = ctx;

    (void)index;
    if (!card_path || !*card_path || card_path[0] == '/' || strlen(card_path) > 48)
        return net_fail(n, UPN_BAD_ANSWER);
    for (const char *p = card_path; *p; p++)
        if (!((*p >= 'A' && *p <= 'Z') || (*p >= '0' && *p <= '9') || *p == '/' || *p == '.' || *p == '_' ||
              *p == '-'))
            return net_fail(n, UPN_BAD_ANSWER);     /* the planner's 8.3 paths only */
    upd_net_close(n);
    n->size = size;                     /* one connection of many failing must not end the whole download */
    n->got = 0;
    n->tries = 0;
    if (!n->no_packed && heap_room(sizeof *n->z) && (n->z = pvPortMalloc(sizeof *n->z))) {
        folder(n, n->path, sizeof n->path, card_path);
        format(n->path + strlen(n->path), sizeof n->path - strlen(n->path), "%s", UPD_NET_PACKED);
        n->sized = 0;
        if (!ask(n) && n->left > 0) {
            n->size = (uint32_t)n->left;        /* its own size: what a cut one's rest must be of */
            n->sized = 1;
            n->z->in_n = n->z->in_at = 0;
            inflate_init(&n->z->f, next_in, n);
            n->packed_seen = 1;
            return 0;
        }
        if (n->err != UPN_OK && !(n->err == UPN_HTTP && n->http == 404) && n->err != UPN_SIZE && n->err != UPN_TOO_BIG)
            return -1;                  /* the link, not the file (upd_net_close: the memory) */
        n->no_packed = !n->packed_seen;     /* one file without does not end it for the rest */
        upd_net_close(n);
        n->size = size;
        n->got = 0;
        n->tries = 0;
    }
    folder(n, n->path, sizeof n->path, card_path);
    n->sized = 1;
    return ask(n);
}

const char *upd_net_why(const struct upd_net *n)
{
    static const char *const why[UPN_N] = {
        [UPN_OK] = "",
        [UPN_NO_WIFI] = "Wi-Fi is not joined",
        [UPN_BUSY] = "the Wi-Fi link is in use by another page",
        [UPN_NO_MEM] = "no memory for the connection",
        [UPN_NO_HOST] = "shackbox.app not found (DNS)",
        [UPN_REFUSED] = "this network does not reach shackbox.app",
        [UPN_TLS] = "the secure connection failed",
        [UPN_TIMEOUT] = "no answer in time",
        [UPN_LOST] = "the connection was lost",
        [UPN_HTTP] = "the server refused the request",
        [UPN_REDIRECT] = "the server sent us to another site",
        [UPN_TOO_BIG] = "the answer was too long",
        [UPN_SIZE] = "the file on the server is not the size the manifest says",
        [UPN_SHORT] = "the download was cut short",
        [UPN_BAD_ANSWER] = "the server's answer was not understood",
    };

    return n->err >= 0 && n->err < UPN_N ? why[n->err] : "?";
}
