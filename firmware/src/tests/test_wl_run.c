/* wl_run.c, Winlink mail on the radio, with fat.c and sd_paths.c on a FAT16
 * card image in RAM and shackbox-modes' Winlink on the PC (its host build):
 *
 * - the page's memory from the heap only while open, all of it back when
 *   it closes (also in the middle of a session);
 * - compose: the message in the outbox file, compressed, its head right;
 *   refused without the GPS's time, a call of our own, a good To or
 *   subject, a body that fits; the catalog request (To INQUIRY, Subject
 *   REQUEST, PUB_PACTOR); read back; deleted; the list read again from
 *   the card after a restart;
 * - TELNET: a whole session with a made-up CMS in a second process (the
 *   library's own gateway role behind the telnet prompts, a ;PQ:
 *   challenge): the call and the public access code as the login, the
 *   password only as its MD5 answer (never in the bytes, never in the
 *   log), our message delivered and moved to the sent box, the CMS's
 *   message received into the inbox and shown; a wrong password refused;
 *   a refused login (*** line) said; no Wi-Fi said; no password typed:
 *   not started;
 * - the modem (wl_link.h): the same session over its byte stream once it
 *   is up (nothing here keys: the modem is stood in for; ARDOP's real one
 *   is test_wl_air's); no connection in time, or a session that ended,
 *   said, with the modem's reason; B2F's bytes never dropped when the
 *   stream takes only part, nor when it ends with the last of them; our
 *   last line (FQ) out before we hang up; a message the card does not
 *   take never told to the gateway as received; a connect that does not
 *   begin has the modem's call ended;
 * - wl_body_of: an inbox message's body for the gateway list's reader.
 *
 * Calls made up (N0CALL, K1ABC); the password is made up too. */
#include <errno.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "rtos.h"
#include "settings.h"
#include "../fs/fat.c"
#include "../fs/sd_paths.c"

#include "../apps/winlink/wl_run.c"

static const char *find_str(const char *h, const char *s)
{
    for (; h && *h; h++) {
        int i = 0;

        while (s[i] && h[i] == s[i])
            i++;
        if (!s[i])
            return h;
    }
    return 0;
}

#define PASS     "test-pw-1"
#define UTC      1797600000u            /* 2026-12-18 13:20 UTC */

static uint8_t image[16 << 20];
static uint8_t zeros[64 * 512] __attribute__((aligned(4)));

/* ------------------------------------------------------------ stand-ins */

static struct settings set;
void settings_get(struct settings *s) { *s = set; }

static int secret_slot = -1;
static char secret[80];
void log_secret(int slot, const char *t)
{
    secret_slot = slot;
    format(secret, sizeof secret, "%s", t ? t : "");
}

/* the transports: a socket to the made-up CMS or gateway (a child process) */
static int sock = -1, sock_state = TCPS_IDLE, opens, open_fails;
static char opened_host[64];
static int opened_port, opened_secure;

static int sock_read(uint8_t *out, int cap)
{
    int n;

    if (sock < 0)
        return 0;
    n = (int)recv(sock, out, (size_t)cap, MSG_DONTWAIT);
    if (n == 0) {
        sock_state = TCPS_CLOSED;
        close(sock);
        sock = -1;
    }
    return n > 0 ? n : 0;
}

static int sock_write(const uint8_t *d, int n)
{
    int k;

    if (sock < 0)
        return 0;
    k = (int)send(sock, d, (size_t)n, MSG_DONTWAIT | MSG_NOSIGNAL);
    return k > 0 ? k : 0;
}

int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t utc)
{
    (void)utc;
    opens++;
    format(opened_host, sizeof opened_host, "%s", host);
    opened_port = port;
    opened_secure = secure;
    sock_state = open_fails ? TCPS_NO_NET : sock >= 0 ? TCPS_OPEN : TCPS_REFUSED;
    return 0;
}
enum tcp_stream_state tcp_stream_state(int *err) { if (err) *err = 0; return sock_state; }
int tcp_stream_write(const uint8_t *d, int n) { return sock_state == TCPS_OPEN ? sock_write(d, n) : 0; }
int tcp_stream_read(uint8_t *out, int cap) { return sock_read(out, cap); }
int tcp_stream_unsent(void) { return 0; }
void tcp_stream_close(void)
{
    if (sock >= 0)
        close(sock);
    sock = -1;
    sock_state = TCPS_IDLE;
}
const char *tcp_stream_name(enum tcp_stream_state s) { return s == TCPS_NO_NET ? "no network" : "other"; }

#ifndef WL_AIR                          /* tests/test_wl_air.c includes this file: ARDOP is its modem */
/* the app's modem (apps/winlink/wl_link.h), stood in for */
static int alink = WL_LINK_WAIT, attached, attaches;
static int part_write;                  /* the stream takes 7 bytes at most a call */
static int held, held_tick;             /* bytes written not yet sent on: on the air for a while */
static uint8_t ring[65536];             /* received, not read yet */
static int ring_n;
static int m_attach(void)
{
    if (attached)
        return -1;
    attached = 1;
    attaches++;
    held = ring_n = 0;
    return 0;
}
static void m_detach(void) { attached = 0; held = 0; }
static void m_pull(void)
{
    int n;

    while (attached && alink == WL_LINK_UP && ring_n < (int)sizeof ring &&
           (n = sock_read(ring + ring_n, (int)sizeof ring - ring_n)) > 0) {
        ring_n += n;
        usleep(2000);                   /* what comes right behind it, a hang-up too, is seen with it */
    }
}
static int m_read(uint8_t *out, int cap)
{
    int n;

    if (!attached)
        return 0;
    n = cap < ring_n ? cap : ring_n;
    memcpy(out, ring, (size_t)n);
    memmove(ring, ring + n, (size_t)(ring_n - n));
    ring_n -= n;
    return n;
}
static uint8_t out_held[512];
static int m_write(const uint8_t *d, int n)
{
    if (!attached || alink != WL_LINK_UP)
        return 0;
    if (part_write && n > 7)
        n = 7;
    if (n > (int)sizeof out_held - held)
        n = (int)sizeof out_held - held;
    memcpy(out_held + held, d, (size_t)n);      /* on the air a little later: lost if let go before */
    held += n;
    held_tick = 3;
    return n;
}
static int m_state(int *idle)
{
    m_pull();                           /* received since the last read: the end never hides them */
    if (attached && held && --held_tick <= 0) {
        sock_write(out_held, held);
        held = 0;
    }
    if (attached && alink == WL_LINK_UP && sock < 0)
        alink = WL_LINK_ENDED;          /* the far end closed: the session over */
    if (idle)
        *idle = !held;
    return attached ? alink : WL_LINK_ENDED;
}
static int m_speed(void) { return 400; }
static const char *m_reason = "no answer";
static void m_why(char *out, int size) { format(out, size, "%s", m_reason); }

const struct wl_link wl_modem = {
    .name = "MODEM",
    .attach = m_attach, .detach = m_detach, .read = m_read, .write = m_write,
    .state = m_state, .speed = m_speed, .why = m_why,
};
#endif

/* ------------------------------------------------------------ the far end (a child process) */

enum { FAR_TELNET = 1, FAR_WRONG_PASS = 2, FAR_REFUSE = 4, FAR_NO_MAIL = 8, FAR_QUICK = 16, FAR_HANGS_UP = 32 };
/* the child's exit: these bits */
enum { GOT_OURS = 1, SAW_PASS = 2, LOGGED_IN = 4, LOGIN_OK = 8, SAW_SECRET_PR = 16, ENDED_WELL = 32, TAKEN = 64 };

static int far_fd;
static uint8_t far_seen[65536];
static int far_seen_n;
static uint8_t far_msg[4096], far_cmsg[4096];
static int far_msg_n, far_cmsg_n;
static uint8_t far_in[8192];
static int far_in_n, far_got;
static int far_mode;

static void far_note(const uint8_t *d, int n)
{
    if (far_seen_n + n <= (int)sizeof far_seen) {
        memcpy(far_seen + far_seen_n, d, (size_t)n);
        far_seen_n += n;
    }
}

static int far_read_line(char *out, int cap)
{
    int n = 0;
    uint8_t c;

    while (n < cap - 1) {
        struct pollfd p = { far_fd, POLLIN, 0 };

        if (poll(&p, 1, 5000) <= 0 || read(far_fd, &c, 1) != 1)
            return -1;
        far_note(&c, 1);
        if (c == '\r' || c == '\n') {
            if (!n)
                continue;
            break;
        }
        out[n++] = (char)c;
    }
    out[n] = 0;
    return n;
}

static void far_put(const char *s)
{
    if (write(far_fd, s, strlen(s)) < 0)
        _exit(100);
}

/* the gateway's store: one message for N0CALL, ours taken in */
static int far_delivered;              /* its message taken (or already had): not offered again */
static int g_outbox_len(void *ctx) { (void)ctx; return !far_delivered; }
static int g_outbox_info(void *ctx, int i, struct sbx_wl_out_info *o)
{
    (void)ctx;
    if (i || far_delivered)
        return 0;
    memset(o, 0, sizeof *o);
    format(o->mid, sizeof o->mid, "%s", "GWMSG0000001");
    o->size = (uint32_t)far_msg_n;
    o->csize = (uint32_t)far_cmsg_n;
    format(o->title, sizeof o->title, "%s", "Net tonight");
    return 1;
}
static int g_outbox_read(void *ctx, const char *mid, uint32_t off, uint8_t *b, int cap)
{
    int n = far_cmsg_n - (int)off;

    (void)ctx, (void)mid;
    if (n > cap)
        n = cap;
    if (n < 0)
        n = 0;
    memcpy(b, far_cmsg + off, (size_t)n);
    return n;
}
static void g_outbox_result(void *ctx, const char *mid, int r)
{
    (void)ctx, (void)mid;
    if (r == SBX_WL_SENT || r == SBX_WL_ALREADY_HAD)
        far_delivered = 1;
}
static int g_inbox_offer(void *ctx, const char *mid, uint32_t s, uint32_t c, uint32_t *res)
{
    (void)ctx, (void)mid, (void)s, (void)c, (void)res;
    far_in_n = 0;
    return SBX_WL_ACCEPT;
}
static int g_inbox_write(void *ctx, const char *mid, uint32_t off, const uint8_t *d, int n)
{
    (void)ctx, (void)mid;
    if (off + (uint32_t)n > sizeof far_in)
        return 0;
    memcpy(far_in + off, d, (size_t)n);
    if ((int)off + n > far_in_n)
        far_in_n = (int)off + n;
    return 1;
}
static int g_inbox_read(void *ctx, const char *mid, uint32_t off, uint8_t *b, int cap)
{
    (void)ctx, (void)mid, (void)off, (void)b, (void)cap;
    return 0;
}
static void g_inbox_done(void *ctx, const char *mid, int ok)
{
    uint8_t raw[8192];
    char v[128];
    int n;

    (void)ctx, (void)mid;
    if (!ok)
        return;
    n = sbx_wl_decompress(far_in, far_in_n, raw, sizeof raw - 1);
    if (n > 0 && sbx_wl_read_header(raw, n, "Subject", 0, v, sizeof v) >= 0 && !strcmp(v, "Hello from the field") &&
        sbx_wl_read_header(raw, n, "To", 0, v, sizeof v) >= 0 && !strcmp(v, "K1ABC"))
        far_got = 1;
}
static int g_password(void *ctx, const char *call, char *out, int cap)
{
    (void)ctx;
    if (strcmp(call, "N0CALL"))
        return 0;
    format(out, cap, "%s", far_mode & FAR_WRONG_PASS ? "other-pw" : PASS);
    return (int)strlen(out);
}

static uint32_t far_ms(void)
{
    struct timespec t;

    clock_gettime(CLOCK_MONOTONIC, &t);
    return (uint32_t)(t.tv_sec * 1000 + t.tv_nsec / 1000000);
}

static int has_bytes(const uint8_t *h, int n, const char *s)
{
    int k = (int)strlen(s);

    for (int i = 0; i + k <= n; i++)
        if (!memcmp(h + i, s, (size_t)k))
            return 1;
    return 0;
}

static void far_run(int fd, int mode)
{
    static const struct sbx_wl_store_ops ops = {
        0, g_outbox_len, g_outbox_info, g_outbox_read, g_outbox_result, g_inbox_offer,
        g_inbox_write, g_inbox_read, g_inbox_done, g_password,
    };
    char line[128];
    uint8_t b[512];
    int n, bits = 0, ev, err, end_at = 0;
    uint32_t t0 = far_ms();

    far_fd = fd;
    far_mode = mode;
    far_delivered = mode & FAR_NO_MAIL ? 1 : 0;
    /* its message for N0CALL */
    far_msg_n = sbx_wl_msg_begin(far_msg, sizeof far_msg, "GWMSG0000001", 2026, 12, 18, 12, 0, "K1ABC",
                                 "Net tonight", "K1ABC");
    sbx_wl_msg_to("N0CALL");
    sbx_wl_msg_body((const uint8_t *)"Net at 0200Z on the usual frequency.\r\n", 38);
    far_msg_n = sbx_wl_msg_finish();
    far_cmsg_n = sbx_wl_compress(far_msg, far_msg_n, far_cmsg, sizeof far_cmsg);
    if (mode & FAR_TELNET) {
        far_put("Callsign :\r");
        if (far_read_line(line, sizeof line) < 0 || strcmp(line, "N0CALL"))
            _exit(101);
        far_put("Password :\r");
        if (far_read_line(line, sizeof line) < 0 || strcmp(line, "CMSTelnet"))
            _exit(102);
        if (mode & FAR_REFUSE) {
            far_put("*** Callsign not authorized\r");
            usleep(100000);
            _exit(0);
        }
    }
    sbx_wl_set_store(&ops);
    sbx_wl_config(SBX_WL_GATEWAY, "WL2K", "", "", 0, 0);
    sbx_wl_set_challenge("23753528");
    sbx_wl_start(far_ms());
    while (far_ms() - t0 < 20000) {
        struct pollfd p = { fd, POLLIN, 0 };

        if (poll(&p, 1, 5) > 0) {
            n = (int)read(fd, b, sizeof b);
            if (n <= 0)
                break;
            far_note(b, n);
            sbx_wl_rx(b, n);
        }
        while ((n = sbx_wl_tx(b, sizeof b)) > 0)
            if (write(fd, b, (size_t)n) != n)
                _exit(103);
        sbx_wl_tick(far_ms(), 1);
        while ((ev = sbx_wl_event(0, &err)) > 0)
            if (ev == SBX_WL_EV_LOGGED_IN)
                bits |= LOGIN_OK;
        if ((mode & FAR_QUICK && sbx_wl_state() >= 6) || (mode & FAR_HANGS_UP && bits & LOGIN_OK))
            break;                      /* hangs up at once, its last bytes just sent */
        if (sbx_wl_state() >= 6 && !end_at)
            end_at = (int)far_ms();
        if (end_at && (int)far_ms() - end_at > 300)
            break;
    }
    if (getenv("WLDBG")) {
        char et[80];

        sbx_wl_error_text(et, sizeof et);
        fprintf(stderr, "far: state %d err %d [%s] seen %d\n", sbx_wl_state(), sbx_wl_error(), et, far_seen_n);
        fwrite(far_seen, 1, (size_t)(far_seen_n < 600 ? far_seen_n : 600), stderr);
        fprintf(stderr, "\n");
    }
    if (far_got)
        bits |= GOT_OURS;
    if (sbx_wl_state() == 6)
        bits |= ENDED_WELL;
    if (far_delivered)
        bits |= TAKEN;
    if (has_bytes(far_seen, far_seen_n, PASS))
        bits |= SAW_PASS;
    if (has_bytes(far_seen, far_seen_n, ";PR:"))
        bits |= SAW_SECRET_PR;
    close(fd);
    _exit(bits);
}

static pid_t far_pid;

static void far_start(int mode)
{
    int sv[2];

    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    fflush(stdout);
    far_pid = fork();
    if (far_pid == 0) {
        close(sv[0]);
        far_run(sv[1], mode);
    }
    close(sv[1]);
    sock = sv[0];
    sock_state = TCPS_IDLE;
}

static int far_end(void)
{
    int status = 0;

    if (sock >= 0)
        close(sock);
    sock = -1;
    waitpid(far_pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* ------------------------------------------------------------ the card */

static void make_card(void)
{
    uint32_t cluster, size;
    FILE *fp;

    if (system("rm -f wl.img; mkfs.vfat -C -F 16 wl.img 16384 >/dev/null") || !(fp = fopen("wl.img", "rb"))) {
        CHECK(!"mkfs.vfat made an image");
        exit(1);
    }
    CHECK_EQ(fread(image, 1, sizeof image, fp), sizeof image);
    fclose(fp);
    host_card(image, sizeof image);
    CHECK_EQ(fat_mount(), 0);
    CHECK_EQ(fat_write(0, "IC-705", zeros, 512 * v.spc, 0x5B87, 0), 0);
    for (uint32_t i = 0; i < v.root_sectors * 512; i += 32) {
        uint8_t *e = image + v.root_lba * 512 + i;

        if (!memcmp(e, "IC-705     ", 11)) {
            e[11] = 0x10;
            e[28] = e[29] = e[30] = e[31] = 0;
        }
    }
    cache_valid = 0;
    CHECK_EQ(fat_find_in(0, "IC-705", 1, &cluster, &size), 0);
    ic705_dir = cluster;
    CHECK_EQ(sdp_start(), 0);
}

/* ------------------------------------------------------------ helpers */

static struct wl_status now_st(void)
{
    struct wl_status s;

    wl_status(&s);
    return s;
}

/* the remote task's turns until the job is done */
static int finish(void)
{
    for (int i = 0; i < 200000 && (now_st().job != WLJ_NONE || ask); i++) {
        wl_poll();
        host_rtos_ticks += 1;
        if (i % 64 == 0)
            usleep(50);
    }
    return now_st().result;
}

static void open_page(void)
{
    CHECK_EQ(wl_open(), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK(now_st().loaded);
}

static void close_page(void)
{
    wl_close();
    wl_poll();
    CHECK(M == 0);
}

static int file_exists(int box, uint32_t num)
{
    uint32_t d, c, s;

    return !locate(box, num, &d, &c, &s);
}

static void fresh_station(void)
{
    memset(&set, 0, sizeof set);
    format(set.ft8_call, sizeof set.ft8_call, "%s", "n0call");
    memcpy(set.ft8_grid, "FN42", 4);
}

/* ------------------------------------------------------------ the tests */

__attribute__((unused)) static void memory(size_t used0)
{
    make_card();
    fresh_station();
    CHECK_EQ(wl_open(), 0);
    CHECK_EQ(wl_open(), -1);            /* once */
    CHECK_EQ(wl_ask_read(WL_IN, 1), -1); /* not listed yet */
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(now_st().n[WL_IN] + now_st().n[WL_OUT] + now_st().n[WL_SENT], 0);
    close_page();
    CHECK_EQ(host_heap_used, used0);
    /* no room */
    host_heap_largest = 1000;
    CHECK_EQ(wl_open(), -1);
    host_heap_largest = (size_t)-1;
    host_heap_full = 0;
    CHECK_EQ(host_heap_used, used0);
    /* no card */
    ic705_dir = 0;
    CHECK_EQ(wl_open(), 0);
    CHECK_EQ(finish(), WLR_NOCARD);
    CHECK(!now_st().loaded);
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

__attribute__((unused)) static void compose(size_t used0)
{
    struct wl_head h;
    uint32_t num;
    char *t;
    static char big[WL_BODY_IN + 10];

    make_card();
    fresh_station();
    open_page();
    /* refusals */
    CHECK_EQ(wl_ask_compose("K1ABC", "Hello", "body", 0), 0);
    CHECK_EQ(finish(), WLR_NO_CLOCK);
    CHECK_EQ(wl_ask_compose("", "Hello", "body", UTC), 0);
    CHECK_EQ(finish(), WLR_BAD_TO);
    CHECK_EQ(wl_ask_compose("K1 ABC!", "Hello", "body", UTC), 0);
    CHECK_EQ(finish(), WLR_BAD_TO);
    CHECK_EQ(wl_ask_compose("K1ABC", "", "body", UTC), 0);
    CHECK_EQ(finish(), WLR_BAD_SUBJECT);
    memset(big, 'x', sizeof big - 1);
    for (int i = 70; i < (int)sizeof big - 1; i += 71)
        big[i] = '\n';                  /* CRLF makes it longer than WL_BODY_IN */
    CHECK_EQ(wl_ask_compose("K1ABC", "Long", big, UTC), 0);
    CHECK_EQ(finish(), WLR_TOO_LONG);
    set.ft8_call[0] = 0;
    CHECK_EQ(wl_ask_compose("K1ABC", "Hello", "body", UTC), 0);
    CHECK_EQ(finish(), WLR_NO_CALL);
    fresh_station();
    CHECK_EQ(now_st().n[WL_OUT], 0);

    /* one made */
    CHECK_EQ(wl_ask_compose("k1abc", "Hello from the field", "All well here.\nBack Sunday.", UTC), 0);
    CHECK_EQ(wl_ask_compose("K1ABC", "x", "y", UTC), -1);     /* one job at a time */
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(now_st().n[WL_OUT], 1);
    CHECK_EQ(wl_row(WL_OUT, 0, &h, &num), 0);
    CHECK_EQ(num, 1);
    CHECK_STR(h.who, "K1ABC");
    CHECK_STR(h.subject, "Hello from the field");
    CHECK_EQ(h.date, UTC - UTC % 60);
    CHECK(strlen(h.mid) == 12);
    CHECK(h.csize > 0 && h.size > h.csize / 2);
    CHECK(file_exists(WL_OUT, 1));
    CHECK_EQ(wl_row(WL_OUT, 1, &h, &num), -1);
    /* read back */
    CHECK_EQ(wl_ask_read(WL_OUT, 1), 0);
    CHECK_EQ(finish(), WLR_OK);
    t = wl_take_text();
    CHECK(t != 0);
    if (t) {
        CHECK(find_str(t, "From: N0CALL\n") != 0);
        CHECK(find_str(t, "To: K1ABC\n") != 0);
        CHECK(find_str(t, "Subject: Hello from the field\n") != 0);
        CHECK(find_str(t, "Date: 2026/12/18 13:20\n") != 0);
        CHECK(find_str(t, "All well here.\nBack Sunday.") != 0);
        CHECK(!strchr(t, '\r'));
        vPortFree(t);
    }
    CHECK(wl_take_text() == 0);         /* once */
    /* the catalog request */
    CHECK_EQ(wl_ask_catalog(UTC + 60), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(now_st().n[WL_OUT], 2);
    CHECK_EQ(wl_row(WL_OUT, 0, &h, &num), 0);  /* the newest first */
    CHECK_EQ(num, 2);
    CHECK_STR(h.who, "INQUIRY");
    CHECK_STR(h.subject, "REQUEST");
    CHECK_EQ(h.flags, WL_F_CATALOG);
    CHECK_EQ(wl_ask_read(WL_OUT, 2), 0);
    CHECK_EQ(finish(), WLR_OK);
    t = wl_take_text();
    CHECK(t && find_str(t, "PUB_PACTOR") != 0);
    vPortFree(t);
    /* after a restart: the same list from the card */
    close_page();
    CHECK_EQ(host_heap_used, used0);
    open_page();
    CHECK_EQ(now_st().n[WL_OUT], 2);
    CHECK_EQ(wl_row(WL_OUT, 1, &h, &num), 0);
    CHECK_EQ(num, 1);
    CHECK_STR(h.subject, "Hello from the field");
    /* deleted */
    CHECK_EQ(wl_ask_delete(WL_OUT, 2), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(now_st().n[WL_OUT], 1);
    CHECK(!file_exists(WL_OUT, 2));
    CHECK_EQ(wl_ask_delete(WL_OUT, 2), 0);
    CHECK_EQ(finish(), WLR_NOT_FOUND);
    CHECK_EQ(wl_ask_read(WL_IN, 5), 0);
    CHECK_EQ(finish(), WLR_NOT_FOUND);
    /* a new one takes the next number: 3 (2 was used) */
    CHECK_EQ(wl_ask_compose("K1ABC", "Again", "x", UTC), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK(file_exists(WL_OUT, 2) || file_exists(WL_OUT, 3));
    CHECK_EQ(wl_ask_delete(WL_OUT, wl_row(WL_OUT, 0, &h, &num) ? 0 : num), 0);
    CHECK_EQ(finish(), WLR_OK);
    close_page();
    CHECK_EQ(host_heap_used, used0);
}

/* a session to its end */
__attribute__((unused)) static int run_session(void)
{
    /* the clock as the far end's: real milliseconds (from where the test left it) */
    uint32_t base = host_rtos_ticks - far_ms(), t0 = far_ms();

    for (int i = 0; now_st().job == WLJ_CONNECT && far_ms() - t0 < 30000; i++) {
        wl_poll();
        host_rtos_ticks = base + far_ms();
        if (i % 16 == 0)
            usleep(200);
    }
    if (getenv("WLDBG"))
        printf("session %d line [%s] wl %d cms %d err %d\n", now_st().session, now_st().line, sbx_wl_state(), sbx_wlcms_state(), sbx_wl_error());
    return now_st().session;
}

__attribute__((unused)) static void telnet(size_t used0)
{
    struct wl_head h;
    uint32_t num;
    char *t;
    int bits;

    make_card();
    fresh_station();
    open_page();
    CHECK_EQ(wl_ask_compose("K1ABC", "Hello from the field", "All well here.", UTC), 0);
    CHECK_EQ(finish(), WLR_OK);

    /* no password typed: not started, nothing opened */
    wl_password_forget();
    opens = 0;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    CHECK_EQ(finish(), WLR_NO_PASS);
    CHECK_EQ(opens, 0);

    /* typed: kept in RAM, masked in the log */
    wl_password_set(PASS);
    CHECK(wl_password_known());
    CHECK_EQ(secret_slot, LOG_SECRET_WLPASS);
    CHECK_STR(secret, PASS);

    /* no Wi-Fi */
    open_fails = 1;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    CHECK_EQ(run_session(), WLX_FAILED);
    CHECK(find_str(now_st().line, "no network") != 0);
    open_fails = 0;

    /* the whole session */
    host_text_clear();
    far_start(FAR_TELNET);
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    CHECK_EQ(run_session(), WLX_DONE);
    CHECK_STR(opened_host, "cms.winlink.org");
    CHECK_EQ(opened_port, 8772);
    CHECK_EQ(opened_secure, 0);
    bits = far_end();
    CHECK(bits >= 0 && (bits & LOGIN_OK));         /* the CMS checked our answer to its challenge */
    CHECK(bits >= 0 && (bits & GOT_OURS));         /* and got our message */
    CHECK(bits >= 0 && (bits & SAW_SECRET_PR));    /* the answer went ... */
    CHECK(bits >= 0 && !(bits & SAW_PASS));        /* ... the password never did */
    CHECK(!host_text_has(PASS));
    CHECK_EQ(now_st().sent, 1);
    CHECK_EQ(now_st().received, 1);
    CHECK(find_str(now_st().line, "1 sent, 1 received") != 0);
    /* ours moved to the sent box, theirs in the inbox */
    CHECK_EQ(now_st().n[WL_OUT], 0);
    CHECK_EQ(now_st().n[WL_SENT], 1);
    CHECK_EQ(now_st().n[WL_IN], 1);
    CHECK(file_exists(WL_SENT, 1));
    CHECK(!file_exists(WL_OUT, 1));
    CHECK_EQ(wl_row(WL_IN, 0, &h, &num), 0);
    CHECK_STR(h.who, "K1ABC");
    CHECK_STR(h.subject, "Net tonight");
    CHECK_STR(h.mid, "GWMSG0000001");
    CHECK_EQ(h.date, 1797595200u);      /* 2026/12/18 12:00 */
    CHECK_EQ(wl_ask_read(WL_IN, num), 0);
    CHECK_EQ(finish(), WLR_OK);
    t = wl_take_text();
    CHECK(t && find_str(t, "Net at 0200Z on the usual frequency.") != 0);
    vPortFree(t);

    /* again: the CMS offers the same message: already had it, nothing new */
    far_start(FAR_TELNET);
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    CHECK_EQ(run_session(), WLX_DONE);
    far_end();
    CHECK_EQ(now_st().n[WL_IN], 1);

    /* a wrong password: refused, said */
    far_start(FAR_TELNET | FAR_WRONG_PASS);
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    CHECK_EQ(run_session(), WLX_FAILED);
    bits = far_end();
    CHECK(bits >= 0 && !(bits & LOGIN_OK));
    CHECK(find_str(now_st().line, "Login refused") != 0 || find_str(now_st().line, "Connection lost") != 0 ||
          find_str(now_st().line, "Failed") != 0);

    /* the CMS refuses the login */
    far_start(FAR_TELNET | FAR_REFUSE);
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    CHECK_EQ(run_session(), WLX_FAILED);
    far_end();
    CHECK(find_str(now_st().line, "Refused: ") != 0);
    CHECK(find_str(now_st().line, "Callsign not authorized") != 0);

    /* the page closed in the middle of a session: stopped, all given back */
    far_start(FAR_TELNET);
    CHECK_EQ(wl_ask_connect(WL_ROUTE_TELNET, 0), 0);
    for (int i = 0; i < 50; i++)
        wl_poll();
    close_page();
    far_end();
    CHECK_EQ(sock, -1);
    CHECK_EQ(host_heap_used, used0);
    CHECK(!host_text_has(PASS));
    wl_password_forget();
    CHECK(!wl_password_known());
    CHECK_EQ(secret_slot, LOG_SECRET_WLPASS);
    CHECK_STR(secret, "");
}

static uint32_t inbox_num = 1;          /* the one message modem() leaves in the inbox */

#ifndef WL_AIR
__attribute__((unused)) static void modem(size_t used0)
{
    struct wl_head h;
    uint32_t num;
    int bits;

    make_card();
    fresh_station();
    wl_password_set(PASS);
    open_page();
    CHECK_EQ(wl_ask_compose("K1ABC", "Hello from the field", "Over the air.", UTC), 0);
    CHECK_EQ(finish(), WLR_OK);

    /* the session never comes up: given up, the stream let go */
    alink = WL_LINK_WAIT;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    for (int i = 0; i < 10; i++)
        wl_poll();
    CHECK(attached);
    CHECK_EQ(now_st().session, WLX_CONNECTING);
    host_rtos_ticks += WL_LINK_WAIT_MS + 1;
    CHECK_EQ(run_session(), WLX_FAILED);
    CHECK_STR(now_st().line, "MODEM: not connected in time");
    CHECK(!attached);
    CHECK(now_st().want_disc);
    /* it ended (CONNECT refused, the page closed) */
    alink = WL_LINK_ENDED;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(run_session(), WLX_FAILED);
    CHECK_STR(now_st().line, "MODEM: no answer");

    /* not begun (no password): the modem, calling already, is sent home */
    alink = WL_LINK_WAIT;
    wl_password_forget();
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(finish(), WLR_NO_PASS);
    CHECK(now_st().want_disc);
    wl_password_set(PASS);
    /* stopped before it began: it does not begin after all */
    attaches = 0;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    wl_ask_stop();
    wl_poll();
    wl_poll();
    CHECK_EQ(now_st().job, WLJ_NONE);
    CHECK_EQ(now_st().session, WLX_FAILED);
    CHECK_STR(now_st().line, "Stopped");
    CHECK(now_st().want_disc);
    CHECK_EQ(attaches, 0);

    /* the gateway hangs up in the middle: said, our message kept */
    far_start(FAR_HANGS_UP);
    alink = WL_LINK_UP;
    m_reason = "disconnected";
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(run_session(), WLX_FAILED);
    far_end();
    CHECK_STR(now_st().line, "Connection lost: disconnected");
    CHECK_EQ(now_st().n[WL_OUT], 1);
    CHECK_EQ(now_st().n[WL_SENT], 0);

    /* up: the whole session, the stream taking 7 bytes a call */
    far_start(0);
    alink = WL_LINK_WAIT;
    part_write = 1;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    for (int i = 0; i < 10; i++)
        wl_poll();
    alink = WL_LINK_UP;
    CHECK_EQ(run_session(), WLX_DONE);
    bits = far_end();
    part_write = 0;
    CHECK(bits >= 0 && (bits & LOGIN_OK));
    CHECK(bits >= 0 && (bits & GOT_OURS));
    CHECK(bits >= 0 && !(bits & SAW_PASS));
    CHECK(bits >= 0 && (bits & ENDED_WELL));
    CHECK_EQ(now_st().n[WL_SENT], 1);
    CHECK_EQ(now_st().n[WL_IN], 1);
    CHECK(now_st().want_disc);          /* the page disconnects the modem */
    CHECK(!attached);
    CHECK_EQ(wl_row(WL_IN, 0, &h, &num), 0);
    CHECK_STR(h.subject, "Net tonight");

    /* the gateway has nothing for us: we end it, and our last line (FQ)
       is out before we hang up, or the gateway says it was cut off */
    CHECK_EQ(wl_ask_compose("K1ABC", "Second", "One more.", UTC), 0);
    CHECK_EQ(finish(), WLR_OK);
    far_start(FAR_NO_MAIL);
    alink = WL_LINK_UP;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(run_session(), WLX_DONE);
    bits = far_end();
    CHECK(bits >= 0 && (bits & ENDED_WELL));
    CHECK_EQ(now_st().n[WL_SENT], 2);

    /* the gateway ends it (FQ) and hangs up in the same breath: the FQ
       and the end come together, and the FQ still counts */
    far_start(FAR_NO_MAIL | FAR_QUICK);
    alink = WL_LINK_UP;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(run_session(), WLX_DONE);
    far_end();

    /* the card does not take the message: said, and the gateway never
       hears that we have it; next time it comes again */
    wl_ask_delete(WL_IN, num);
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(now_st().n[WL_IN], 0);
    far_start(0);
    alink = WL_LINK_UP;
    host_card_all_write_fail(1);
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(run_session(), WLX_FAILED);
    host_card_all_write_fail(0);
    bits = far_end();
    CHECK(bits >= 0 && !(bits & TAKEN));
    CHECK(find_str(now_st().line, "stays at the gateway") != 0);
    CHECK_EQ(now_st().n[WL_IN], 0);
    far_start(0);
    alink = WL_LINK_UP;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    CHECK_EQ(run_session(), WLX_DONE);
    bits = far_end();
    CHECK(bits >= 0 && (bits & TAKEN));
    CHECK_EQ(now_st().n[WL_IN], 1);
    CHECK_EQ(wl_row(WL_IN, 0, &h, &inbox_num), 0);
    close_page();
    CHECK_EQ(host_heap_used, used0);
    wl_password_forget();
}
#endif

static char body_got[256];
static int body_n;
static void body_fn(const char *s, int n, void *ctx)
{
    (void)ctx;
    if (body_n + n < (int)sizeof body_got) {
        memcpy(body_got + body_n, s, (size_t)n);
        body_n += n;
        body_got[body_n] = 0;
    }
}

__attribute__((unused)) static void body_of(size_t used0)
{
    /* (the card from modem(): one inbox message) */
    body_n = 0;
    CHECK_EQ(wl_body_of(inbox_num, body_fn, 0), WLR_OK);
    CHECK(find_str(body_got, "Net at 0200Z") != 0);
    CHECK_EQ(wl_body_of(inbox_num + 7, body_fn, 0), WLR_NOT_FOUND);
    CHECK_EQ(host_heap_used, used0);
}

#ifndef WL_AIR
int main(void)
{
    size_t used0 = host_heap_used;

    signal(SIGPIPE, SIG_IGN);
    memory(used0);
    compose(used0);
#ifdef WL_FAKE_LIB
    printf("test_wl_run: no PC build of shackbox-modes: the sessions not tried (the stand-in, sim/fake_winlink.c)\n");
#else
    telnet(used0);
    modem(used0);
    body_of(used0);
#endif
    return check_done("test_wl_run");
}
#endif
