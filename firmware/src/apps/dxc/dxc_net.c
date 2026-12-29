/* The DX CLUSTER app's connection: see dxc_net.h. Written to the
 * socket: the login line, and SPOT ME's confirmed line; nothing else.
 * Every cluster byte is data, fed to the library's parser and nowhere
 * else. */
#include "dxc_cfg.h"
#include "dxc_net.h"
#include "lib.h"
#include "shackbox_dxc.h"
#include "tcp_stream.h"

#define WORK_BYTES    16384             /* room for sbx_dxc's work (~12 kB); checked at build */
#define CHUNK         512               /* read this much a turn */
#define RELOGIN_MS    6000              /* no byte that long after OPEN: send the login once more */
#define CALL_MAX      16

/* a telnet filter's state, so an IAC sequence split across reads is kept */
enum { TN_TEXT, TN_IAC, TN_OPT, TN_SB, TN_SB_IAC };

static struct {
    _Alignas(8) uint8_t work[WORK_BYTES];
    int have_work;
    char host[DXC_HOST_MAX + 1];
    int port;
    char call[CALL_MAX + 1];
    int state;                          /* enum dxc_state */
    int logged_in;
    uint32_t open_ms;                   /* OPEN first seen */
    uint32_t rx_bytes;
    int relogged;
    int tn;                             /* telnet filter state */
    int worked_n;                       /* entries in the worked list */
    char err[48];
} d;

int dxc_net_build(void)
{
    uint32_t need = sbx_dxc_work_size();

    if (need > WORK_BYTES || sbx_dxc_work_init(d.work, WORK_BYTES) != 0) {
        d.have_work = 0;
        d.state = DXC_NOWORK;
        return -1;
    }
    d.have_work = 1;
    d.state = DXC_OFF;
    /* 15 min dedup, 1 h age-out, 200 Hz tolerance (the library's own
     * defaults; set here so a port need not match them) */
    sbx_dxc_config(d.work, 900, 3600, 200);
    return 0;
}

void dxc_net_free(void)
{
    dxc_net_disconnect();
    if (d.have_work)
        sbx_dxc_work_done(d.work);
    d.have_work = 0;
    d.state = DXC_OFF;
}

void dxc_net_set_server(const char *host, int port)
{
    int i = 0;

    d.host[0] = 0;
    if (host)
        for (; host[i] && i < DXC_HOST_MAX; i++)
            d.host[i] = host[i];
    d.host[i] = 0;
    d.port = port >= 1 && port <= 65535 ? port : DXC_PORT_DEF;
}

void dxc_net_set_login(const char *call)
{
    int i = 0;

    d.call[0] = 0;
    if (call)
        for (; call[i] && i < CALL_MAX; i++)
            d.call[i] = call[i];
    d.call[i] = 0;
}

int dxc_net_has_server(void)
{
    return d.host[0] != 0;
}

int dxc_net_has_login(void)
{
    return d.call[0] != 0;
}

void dxc_net_connect(void)
{
    if (!d.have_work) {
        d.state = DXC_NOWORK;
        return;
    }
    if (!d.host[0] || !d.call[0]) {
        d.state = DXC_OFF;
        return;
    }
    dxc_net_disconnect();
    d.logged_in = 0;
    d.relogged = 0;
    d.rx_bytes = 0;
    d.tn = TN_TEXT;
    d.err[0] = 0;
    if (tcp_stream_open(d.host, (uint16_t)d.port, TCP_STREAM_PLAIN, 0) != 0) {
        d.state = DXC_ERR;
        format(d.err, sizeof d.err, "%s", "busy");
        return;
    }
    d.state = DXC_OPENING;
}

void dxc_net_disconnect(void)
{
    tcp_stream_close();
    d.logged_in = 0;
    if (d.state == DXC_OPENING || d.state == DXC_UP)
        d.state = DXC_OFF;
}

static void send_login(void)
{
    uint8_t line[CALL_MAX + 3];
    int n = format((char *)line, sizeof line, "%s\r\n", d.call);

    if (n > 0 && n < (int)sizeof line)
        tcp_stream_write(line, n);      /* the call only: told to the operator */
}

int dxc_net_send_line(const char *line)
{
    uint8_t b[96];
    int n = 0;

    if (d.state != DXC_UP || !line || !line[0])
        return -1;
    for (; line[n]; n++) {
        if (n >= (int)sizeof b - 2 || line[n] < 0x20 || line[n] > 0x7E)
            return -1;                  /* one line, plain text */
        b[n] = (uint8_t)line[n];
    }
    b[n++] = '\r';
    b[n++] = '\n';
    return tcp_stream_write(b, n) == n ? 0 : -1;
}

/* copy @in[0..@n) to @out, dropping telnet IAC negotiation; returns the
 * kept length. @out must hold at least @n bytes. The options are not
 * answered: a read-only cluster session needs none. */
static int telnet_strip(const uint8_t *in, int n, uint8_t *out)
{
    int w = 0;

    for (int i = 0; i < n; i++) {
        uint8_t b = in[i];

        switch (d.tn) {
        case TN_TEXT:
            if (b == 255)               /* IAC */
                d.tn = TN_IAC;
            else
                out[w++] = b;
            break;
        case TN_IAC:
            if (b == 255) {             /* IAC IAC -> a literal 0xFF */
                out[w++] = 255;
                d.tn = TN_TEXT;
            } else if (b == 250) {      /* SB: subnegotiation until IAC SE */
                d.tn = TN_SB;
            } else if (b >= 251 && b <= 254) {  /* WILL/WONT/DO/DONT: one option byte follows */
                d.tn = TN_OPT;
            } else {                    /* a two-byte command (NOP, etc.) */
                d.tn = TN_TEXT;
            }
            break;
        case TN_OPT:
            d.tn = TN_TEXT;             /* the option byte, dropped */
            break;
        case TN_SB:
            if (b == 255)
                d.tn = TN_SB_IAC;
            break;
        case TN_SB_IAC:
            d.tn = b == 240 ? TN_TEXT : TN_SB;  /* SE ends it; else stay in SB */
            break;
        default:
            d.tn = TN_TEXT;
            break;
        }
    }
    return w;
}

int dxc_net_step(uint32_t ms, int joined)
{
    uint8_t buf[CHUNK], clean[CHUNK];
    int err = 0, changed = 0;
    enum tcp_stream_state s;

    if (d.state != DXC_OPENING && d.state != DXC_UP && d.state != DXC_CLOSED)
        return 0;
    s = tcp_stream_state(&err);
    switch (s) {
    case TCPS_OPENING:
        break;                          /* still connecting (tcp_stream times it out) */
    case TCPS_OPEN:
    case TCPS_CLOSED:                   /* the peer closed: read what is left first */
        if (d.state == DXC_OPENING) {
            d.state = DXC_UP;
            d.open_ms = ms;
            send_login();
            d.logged_in = 1;
            changed = 1;
        }
        for (;;) {
            int n = tcp_stream_read(buf, (int)sizeof buf), k;

            if (n <= 0)
                break;
            d.rx_bytes += (uint32_t)n;
            k = telnet_strip(buf, n, clean);
            if (k > 0 && d.have_work) {
                if (sbx_dxc_feed(d.work, clean, k, (int64_t)(ms / 1000u)) > 0)
                    changed = 1;
            }
        }
        if (s == TCPS_CLOSED) {
            d.state = DXC_CLOSED;
            changed = 1;
        } else if (!d.rx_bytes && !d.relogged && ms - d.open_ms > RELOGIN_MS) {
            send_login();               /* some clusters wait for the first line */
            d.relogged = 1;
        }
        break;
    case TCPS_IDLE:
        d.state = DXC_OFF;
        changed = 1;
        break;
    default:                            /* every failure */
        d.state = DXC_ERR;
        format(d.err, sizeof d.err, "%s", tcp_stream_name(s));
        changed = 1;
        break;
    }
    (void)joined;
    return changed;
}

void dxc_net_set_filter(uint32_t bands, uint32_t modes, uint32_t continents)
{
    if (d.have_work)
        sbx_dxc_set_filter(d.work, bands, modes, continents);
}

int dxc_net_count(void)
{
    return d.have_work ? sbx_dxc_count_filtered(d.work) : 0;
}

int dxc_net_get(int i, struct sbx_dxc_spot *out)
{
    return d.have_work && sbx_dxc_get_filtered(d.work, i, out) == 1 ? 0 : -1;    /* the library: 1 a spot, 0 past the end */
}

void dxc_net_worked_clear(void)
{
    if (d.have_work)
        sbx_dxc_worked_clear(d.work);
    d.worked_n = 0;
}

int dxc_net_worked_add(uint16_t dxcc, uint8_t band, int mode)
{
    int r;

    if (!d.have_work)
        return -1;
    r = sbx_dxc_worked_add(d.work, dxcc, band, mode);
    if (r == 1)                         /* the library: 1 added, 0 not (full, there already) */
        d.worked_n++;
    return r == 1 ? 0 : -1;
}

int dxc_net_feed_text(const char *s, int len, uint32_t ms)
{
    if (!d.have_work || !s || len <= 0)
        return 0;
    return sbx_dxc_feed(d.work, (const uint8_t *)s, len, (int64_t)(ms / 1000u));
}

void dxc_net_prune(uint32_t ms)
{
    if (d.have_work)
        sbx_dxc_prune(d.work, (int64_t)(ms / 1000u));
}

void dxc_net_status(struct dxc_status *out)
{
    if (!out)
        return;
    out->state = d.state;
    out->joined = 0;
    out->rx_bytes = d.rx_bytes;
    out->spots = d.have_work ? sbx_dxc_count(d.work) : 0;
    out->shown = dxc_net_count();
    out->solar_valid = 0;
    out->worked_loaded = d.worked_n > 0;
    out->err[0] = 0;
    if (d.err[0])
        format(out->err, sizeof out->err, "%s", d.err);
    if (d.have_work) {
        struct sbx_dxc_solar sol;

        sbx_dxc_last_solar(d.work, &sol);
        if (sol.sfi >= 0 || sol.a >= 0 || sol.k >= 0 || sol.r >= 0) {
            out->solar = sol;
            out->solar_valid = 1;
        }
    }
}
