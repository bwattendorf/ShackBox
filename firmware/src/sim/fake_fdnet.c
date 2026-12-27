/* A stand-in for shackbox-modes' Field Day log (shackbox_fdnet.h), its
 * lent-memory calls (sbx_fdnet_work_* and the _in calls), for the
 * simulator (sim.mk takes every .c file in sim/) and for the host test
 * tests/test_fd_net.c when the library's own PC build is not there (with it
 * the test runs on the library). Its log lives in the work it is lent:
 * entries in order per node, a contact a dupe if the same call, band and
 * mode counts already; 'E' an entry, 'S' a STATUS, 'R' an ask. It is not
 * the library: the real rules (numbering, gaps, the score) are tested
 * there.
 *
 * For the simulator, udp_bcast_* (wifi/udp_bcast.h) too: the socket open
 * while asked, what is sent counted, and a made-up second station (node 2,
 * N0CALL and K1ABC worked) heard once the page has sent its first STATUS.
 * Nothing goes on a network; nothing tunes or transmits. */
#include <stdint.h>
#include "lib.h"
#include "shackbox_fdnet.h"
#include "udp_bcast.h"

/* -- the library's stand-in, its log in the work it is lent */
#define FAKE_N 64
struct fake {
    uint32_t magic;
    int node, n;
    uint32_t resumed;
    struct sbx_fdnet_entry e[FAKE_N];
};
#define FAKE_MAGIC 0x46444E54u
#define F(w) ((struct fake *)(w))

static int band_of(uint32_t khz)
{
    return khz >= 7000 && khz <= 7300 ? 40 : khz >= 14000 && khz <= 14350 ? 20 : khz >= 3500 && khz <= 4000 ? 80 : 0;
}

static int good(void *w)
{
    return w && F(w)->magic == FAKE_MAGIC;
}

uint32_t sbx_fdnet_work_size(void)
{
    return sizeof(struct fake);
}

int sbx_fdnet_work_init(void *mem, uint32_t len)
{
    if (!mem)
        return -1;
    if (len < sizeof(struct fake))
        return -2;
    memset(mem, 0, sizeof(struct fake));
    F(mem)->magic = FAKE_MAGIC;
    F(mem)->node = 1;
    return 0;
}

void sbx_fdnet_work_done(void *w)
{
    if (good(w))
        F(w)->magic = 0;
}

int sbx_fdnet_init_in(void *w, int node)
{
    if (!good(w))
        return SBX_FDNET_BAD_WORK;
    if (node < 1 || node > 255)
        return -2;
    F(w)->node = node;
    F(w)->n = 0;
    F(w)->resumed = 0;
    return 0;
}

static uint32_t have(void *w, int node)
{
    uint32_t m = 0;

    for (int i = 0; i < F(w)->n; i++)
        if (F(w)->e[i].node == node && F(w)->e[i].seq > m)
            m = F(w)->e[i].seq;
    return m;
}

uint32_t sbx_fdnet_last_own_in(void *w)
{
    uint32_t h;

    if (!good(w))
        return 0;
    h = have(w, F(w)->node);
    return h > F(w)->resumed ? h : F(w)->resumed;
}

void sbx_fdnet_resume_in(void *w, uint32_t last)
{
    if (good(w) && last > F(w)->resumed)
        F(w)->resumed = last;
}

static void restate(void *w)
{
    struct sbx_fdnet_entry *e = F(w)->e;
    int n = F(w)->n;

    for (int i = 0; i < n; i++) {
        if (e[i].kind)
            continue;
        e[i].state = 1;
        for (int j = 0; j < n; j++)
            if (e[j].kind == 1 && e[j].void_node == e[i].node && e[j].void_seq == e[i].seq)
                e[i].state = -1;
    }
    for (int i = 0; i < n; i++)
        for (int j = 0; j < i && e[i].state == 1; j++)
            if (!e[j].kind && e[j].state == 1 && !strcmp(e[j].call, e[i].call) && e[j].mode == e[i].mode &&
                band_of(e[j].khz) == band_of(e[i].khz))
                e[i].state = 0;
}

static int put(void *w, const struct sbx_fdnet_entry *e, uint8_t *out, int cap)
{
    if (F(w)->n == FAKE_N)
        return -1;
    F(w)->e[F(w)->n++] = *e;
    restate(w);
    if (cap < (int)sizeof *e + 1)
        return -4;
    out[0] = 'E';
    memcpy(out + 1, e, sizeof *e);
    return (int)sizeof *e + 1;
}

int sbx_fdnet_is_dupe_in(void *w, uint32_t khz, int mode, const char *call)
{
    if (!good(w))
        return SBX_FDNET_BAD_WORK;
    if (!band_of(khz) || !call || !call[0])
        return -2;
    for (int i = 0; i < F(w)->n; i++) {
        struct sbx_fdnet_entry *e = &F(w)->e[i];

        if (!e->kind && e->state == 1 && !strcmp(e->call, call) && e->mode == mode && band_of(e->khz) == band_of(khz))
            return 1;
    }
    return 0;
}

int sbx_fdnet_log_in(void *w, uint32_t time, uint32_t khz, int mode, const char *call, const char *class_,
                     const char *section, uint8_t *out, int cap)
{
    struct sbx_fdnet_entry e;

    if (!good(w))
        return SBX_FDNET_BAD_WORK;
    if (!band_of(khz) || !call[0] || strlen(call) > 12 || strlen(class_) > 4 || strlen(section) > 4)
        return -2;
    memset(&e, 0, sizeof e);
    e.node = F(w)->node;
    e.seq = sbx_fdnet_last_own_in(w) + 1;
    e.time = time;
    e.khz = khz;
    e.mode = mode;
    strcpy(e.call, call);
    strcpy(e.class_, class_);
    strcpy(e.section, section);
    return put(w, &e, out, cap);
}

int sbx_fdnet_void_in(void *w, int node, uint32_t seq, uint8_t *out, int cap)
{
    struct sbx_fdnet_entry e;

    if (!good(w))
        return SBX_FDNET_BAD_WORK;
    memset(&e, 0, sizeof e);
    e.node = F(w)->node;
    e.seq = sbx_fdnet_last_own_in(w) + 1;
    e.kind = 1;
    e.void_node = node;
    e.void_seq = seq;
    return put(w, &e, out, cap);
}

/* 'S' node count: what the sender holds of its own */
int sbx_fdnet_status_in(void *w, uint8_t *out, int cap)
{
    if (!good(w))
        return SBX_FDNET_BAD_WORK;
    if (cap < 3)
        return -4;
    out[0] = 'S';
    out[1] = (uint8_t)F(w)->node;
    out[2] = (uint8_t)have(w, F(w)->node);
    return 3;
}

/* 'E' + an entry: kept if it is its node's next; 'S' showing more than
 * held: answered with 'R' (asked for); 'R' for this node: its entries
 * sent again */
void sbx_fdnet_receive_in(void *w, const uint8_t *msg, int len, sbx_fdnet_send_fn send, void *ctx)
{
    struct sbx_fdnet_entry e;

    if (!good(w))
        return;
    if (len == (int)sizeof e + 1 && msg[0] == 'E') {
        memcpy(&e, msg + 1, sizeof e);
        if (e.seq == have(w, e.node) + 1 && F(w)->n < FAKE_N) {
            F(w)->e[F(w)->n++] = e;
            restate(w);
        }
    } else if (len == 3 && msg[0] == 'S' && msg[2] > have(w, msg[1])) {
        uint8_t r[2] = { 'R', msg[1] };

        send(ctx, r, 2);
    } else if (len == 2 && msg[0] == 'R' && msg[1] == F(w)->node) {    /* asked: ours again */
        uint8_t m[1 + sizeof e];

        for (int i = 0; i < F(w)->n; i++)
            if (F(w)->e[i].node == F(w)->node) {
                m[0] = 'E';
                memcpy(m + 1, &F(w)->e[i], sizeof e);
                send(ctx, m, (int)sizeof m);
            }
    }
}

void sbx_fdnet_tally_in(void *w, struct sbx_fdnet_tally *t)
{
    memset(t, 0, sizeof *t);
    if (good(w))
        t->entries = (uint32_t)F(w)->n;
}

int sbx_fdnet_entry_in(void *w, int i, struct sbx_fdnet_entry *out)
{
    if (!good(w) || i < 0 || i >= F(w)->n)
        return 0;
    *out = F(w)->e[i];
    return 1;
}

/* -- the network's stand-in (the simulator): node 2's log, heard */
static struct {
    int open, queued, rd;
    uint32_t sent, received;
    uint8_t msg[2][1 + sizeof(struct sbx_fdnet_entry)];
} ub;

void udp_bcast_open(uint16_t port)
{
    (void)port;
    ub.open = 1;
}

void udp_bcast_close(void)
{
    ub.open = 0;
    ub.queued = ub.rd = 0;
}

static void peer_entry(int k, uint32_t seq, uint32_t khz, int mode, const char *call, const char *cls,
                       const char *sec)
{
    struct sbx_fdnet_entry e;

    memset(&e, 0, sizeof e);
    e.node = 2;
    e.seq = seq;
    e.time = 1782590400u + seq * 300;   /* the 2026 Field Day's Saturday, 20:00 UTC on */
    e.khz = khz;
    e.mode = mode;
    e.state = 1;
    strcpy(e.call, call);
    strcpy(e.class_, cls);
    strcpy(e.section, sec);
    ub.msg[k][0] = 'E';
    memcpy(ub.msg[k] + 1, &e, sizeof e);
}

int udp_bcast_send(const void *p, int n)
{
    if (!ub.open || n <= 0)
        return 0;
    ub.sent++;
    if (!ub.queued && ((const uint8_t *)p)[0] == 'S') {     /* the page's STATUS: node 2 answers */
        peer_entry(0, 1, 14025, SBX_FDNET_CW, "N0CALL", "3A", "CT");
        peer_entry(1, 2, 7200, SBX_FDNET_PHONE, "K1ABC", "1D", "ENY");
        ub.queued = 2;
        ub.rd = 0;
    }
    return 1;
}

int udp_bcast_recv(void *p, int cap)
{
    int len = (int)sizeof ub.msg[0];

    if (!ub.open || ub.rd >= ub.queued || cap < len)
        return 0;
    memcpy(p, ub.msg[ub.rd++], (unsigned)len);
    ub.received++;
    return len;
}

void udp_bcast_info(struct udp_bcast_info *i)
{
    memset(i, 0, sizeof *i);
    i->open = ub.open;
    i->sent = ub.sent;
    i->received = ub.received;
}

/* the web page's JSON feed and log: the stand-in writes an empty object,
 * so a build without the real library links and the page shows nothing
 * (the real feed is tested with the PC build, test_fd_net + crates/fdnet) */
int sbx_fdnet_feed_json_in(void *w, const struct sbx_fdnet_feed_in *in, uint32_t from, uint8_t *out, int cap)
{
    (void)w, (void)in, (void)from;
    if (!out || cap < 2)
        return 0;
    out[0] = '{';
    out[1] = '}';
    return 2;
}

int sbx_fdnet_log_json_in(void *w, const struct sbx_fdnet_feed_in *in, uint32_t from, uint8_t *out, int cap)
{
    return sbx_fdnet_feed_json_in(w, in, from, out, cap);
}
