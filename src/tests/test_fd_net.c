/* MENU > DIGITAL > FIELD DAY's shared log (app/fd_net.c): the radio's mode
 * as the log's, the exchange typed, the log's memory lent from the heap
 * only while the network is on, STATUS every 5 s, what is heard to the
 * library and its answers out, striking out, the rows, and the numbering
 * across a restart (the last own number kept on the "card" and given back
 * to the library). Run on shackbox-modes' own fdnet, its PC build (src/
 * Makefile TEST_SRC_fd_net, as test_emg), with a second log in the test as
 * another station in the tent; without that build on a stand-in with the
 * same calls (entries in order per node, a contact a dupe if the same
 * call, band and mode counts already), and it says so. The library's own
 * tests cover its rules (numbering, gaps, dupes, the score, lossy networks
 * of four nodes). Fixtures: N0CALL, K1ABC, made-up calls. */
#include <stdio.h>
#include "rtos.h"
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "shackbox_fdnet.h"
#include "../app/page_mem.c"
#undef LOG_TAG                          /* page_mem.c's, then fd_net.c's */
#include "../app/fd_net.c"

#ifndef FDNET_REAL_LIB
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
#endif

/* -- the network's stand-in: what was sent, what is to be heard */
static uint8_t sent[1100][SBX_FDNET_MSG_MAX + 8];
static int sent_len[1100], sent_n, send_full;
static uint8_t heard[16][SBX_FDNET_MSG_MAX + 8];
static int heard_len[16], heard_rd, heard_wr;

static int fake_send(const void *p, int len)
{
    if (send_full || sent_n == 1100)
        return 0;
    memcpy(sent[sent_n], p, (unsigned)len);
    sent_len[sent_n++] = len;
    return 1;
}

static int fake_recv(void *p, int cap)
{
    int len;

    if (heard_rd == heard_wr)
        return 0;
    len = heard_len[heard_rd % 16];
    if (len > cap)
        return 0;
    memcpy(p, heard[heard_rd % 16], (unsigned)len);
    heard_rd++;
    return len;
}

static void hear(const uint8_t *p, int len)
{
    memcpy(heard[heard_wr % 16], p, (unsigned)len);
    heard_len[heard_wr++ % 16] = len;
}

/* -- the card's stand-in: the last own number kept, for one node */
static int card_node, saves;
static uint32_t card_last;

static void card_save(int node, uint32_t last)
{
    card_node = node;
    card_last = last;
    saves++;
}

static uint32_t card_load(int node)
{
    return node == card_node ? card_last : 0;
}

static const struct fd_net_io io = { fake_send, fake_recv, card_save, card_load };

/* -- another station in the tent: a log of its own in the test's memory */
static void *peer;

static void peer_send(void *ctx, const uint8_t *msg, int len)
{
    (void)ctx;
    hear(msg, len);                     /* its answers reach this node */
}

static void peer_start(int node)
{
    uint32_t size = sbx_fdnet_work_size();

    if (!peer)
        peer = malloc(size);
    CHECK_EQ(sbx_fdnet_work_init(peer, size), 0);
    CHECK_EQ(sbx_fdnet_init_in(peer, node), 0);
}

/* what this node sent from message @from on, heard by the peer */
static void peer_hears(int from)
{
    for (int i = from; i < sent_n; i++)
        sbx_fdnet_receive_in(peer, sent[i], sent_len[i], peer_send, 0);
}

/* the peer's entries of node @node: how many, the highest number */
static int peer_holds(int node, uint32_t *top)
{
    struct sbx_fdnet_entry e;
    int k = 0;

    *top = 0;
    for (int i = 0; sbx_fdnet_entry_in(peer, i, &e); i++)
        if (e.node == node) {
            k++;
            if (e.seq > *top)
                *top = e.seq;
        }
    return k;
}

/* the radio switched off: the network off, RAM gone; the card kept */
static void power_off(void)
{
    fd_net_stop();
    memset(&n, 0, sizeof n);
}

static void fresh(void)
{
    power_off();
    card_node = 0;
    card_last = 0;
    saves = 0;
    sent_n = send_full = 0;
    heard_rd = heard_wr = 0;
}

static void modes(void)
{
    CHECK_EQ(fd_net_mode(RADIO_CW), SBX_FDNET_CW);
    CHECK_EQ(fd_net_mode(RADIO_CWR), SBX_FDNET_CW);
    CHECK_EQ(fd_net_mode(RADIO_USB), SBX_FDNET_PHONE);
    CHECK_EQ(fd_net_mode(RADIO_LSB), SBX_FDNET_PHONE);
    CHECK_EQ(fd_net_mode(RADIO_AM), SBX_FDNET_PHONE);
    CHECK_EQ(fd_net_mode(RADIO_FM), SBX_FDNET_PHONE);
    CHECK_EQ(fd_net_mode(RADIO_DV), SBX_FDNET_PHONE);
    CHECK_EQ(fd_net_mode(RADIO_M17), SBX_FDNET_PHONE);
    CHECK_EQ(fd_net_mode(RADIO_RTTY), SBX_FDNET_DIGITAL);
    CHECK_EQ(fd_net_mode(RADIO_WFM), -1);
    CHECK_EQ(fd_net_mode(-1), -1);
    CHECK_EQ(fd_net_mode(999), -1);
    CHECK_STR(fd_net_mode_name(SBX_FDNET_CW), "CW");
    CHECK_STR(fd_net_mode_name(SBX_FDNET_PHONE), "PH");
    CHECK_STR(fd_net_mode_name(SBX_FDNET_DIGITAL), "DG");
    CHECK_STR(fd_net_mode_name(7), "?");
}

static void exchanges(void)
{
    static const struct { const char *in, *cls, *sec; } good_ones[] = {
        { "2A CT", "2A", "CT" }, { "2a ct", "2A", "CT" }, { "12F  ENY", "12F", "ENY" }, { " 1D DX ", "1D", "DX" },
        { "3B WCF", "3B", "WCF" }, { "99E NNY", "99E", "NNY" },
    };
    static const char *const bad[] = {
        "", "2A", "2ACT", "A CT", "0A CT", "05A CT", "2G CT", "2A C", "2A CTXYZ", "123A CT", "2A C1", "2A CT X", 0,
    };
    char c[FD_NET_EXCH_MAX + 1], s[FD_NET_EXCH_MAX + 1];

    for (int i = 0; i < (int)(sizeof good_ones / sizeof good_ones[0]); i++) {
        CHECK_EQ(fd_net_exch(good_ones[i].in, c, s), 1);
        CHECK_STR(c, good_ones[i].cls);
        CHECK_STR(s, good_ones[i].sec);
    }
    for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
        CHECK_EQ(fd_net_exch(bad[i], c, s), 0);
        CHECK_STR(c, "");
        CHECK_STR(s, "");
    }
}

/* the log's memory: taken from the heap when the network goes on, given
 * back when it goes off, never held twice, refused without the room */
static void lent_memory(void)
{
    size_t before;
    int blocks;

    fresh();
    before = host_heap_used;
    blocks = host_heap_blocks;
    CHECK_EQ(fd_net_on(), 0);
    CHECK_EQ(fd_net_start(0, &io, 0), -2);
    CHECK_EQ(fd_net_start(256, &io, 0), -2);
    CHECK_EQ(host_heap_used, before);   /* a bad node takes nothing */
    CHECK_EQ(fd_net_start(3, &io, 0), 0);
    CHECK_EQ(fd_net_on(), 1);
    CHECK_EQ(host_heap_used, before + sbx_fdnet_work_size());
    CHECK_EQ(host_heap_blocks, blocks + 1);
    CHECK(sbx_fdnet_work_size() > 1000);
    /* another node set while on: the same block, the log from empty */
    CHECK_EQ(fd_net_log(0, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_start(4, &io, 0), 0);
    CHECK_EQ(host_heap_blocks, blocks + 1);
    CHECK_EQ(fd_net_node(), 4);
    {
        char t[80];
        int st;

        CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 0);
    }
    /* off: given back, the node kept; nothing logged, read or sent */
    fd_net_stop();
    CHECK_EQ(fd_net_on(), 0);
    CHECK_EQ(host_heap_used, before);
    CHECK_EQ(host_heap_blocks, blocks);
    CHECK_EQ(fd_net_node(), 4);
    CHECK_EQ(fd_net_log(0, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), -3);
    CHECK_EQ(fd_net_is_dupe(14025, SBX_FDNET_CW, "K1ABC"), -3);
    CHECK_EQ(fd_net_strike_last(), -3);
    fd_net_stop();                      /* twice: nothing given back twice */
    CHECK_EQ(host_heap_blocks, blocks);
    /* on again (the page opened): taken again for the same node */
    CHECK_EQ(fd_net_resume(&io, 0), 4);
    CHECK_EQ(host_heap_used, before + sbx_fdnet_work_size());
    fd_net_stop();
    /* no room: refused, nothing held, the page says so */
    host_heap_largest = sbx_fdnet_work_size() - 1;
    CHECK_EQ(fd_net_resume(&io, 0), -6);
    CHECK_EQ(fd_net_start(5, &io, 0), -6);
    CHECK_EQ(fd_net_on(), 0);
    CHECK_EQ(host_heap_used, before);
    host_heap_largest = (size_t)-1;
    /* never set: nothing to resume, nothing taken */
    fresh();
    CHECK_EQ(fd_net_resume(&io, 0), 0);
    CHECK_EQ(host_heap_used, before);
}

static void start_and_status(void)
{
    uint32_t top;

    fresh();
    CHECK_EQ(fd_net_node(), 0);
    CHECK_EQ(fd_net_log(0, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), -3);
    fd_net_poll(0);
    CHECK_EQ(sent_n, 0);                /* not started: nothing */
    CHECK_EQ(fd_net_start(3, &io, 1000), 0);
    /* a STATUS at once, then every 5 s */
    fd_net_poll(1000);
    CHECK_EQ(sent_n, 1);
    for (uint32_t t = 1100; t < 1000 + FD_NET_STATUS_MS; t += 100)
        fd_net_poll(t);
    CHECK_EQ(sent_n, 1);
    fd_net_poll(1000 + FD_NET_STATUS_MS);
    CHECK_EQ(sent_n, 2);
    /* another station's contacts, heard, go to the library */
    peer_start(7);
    {
        uint8_t m[SBX_FDNET_MSG_MAX];
        int len = sbx_fdnet_log_in(peer, 1750000000u, 7030, SBX_FDNET_CW, "N0CALL", "1D", "DX", m, sizeof m);

        CHECK(len > 0);
        hear(m, len);
    }
    fd_net_poll(7000);
    CHECK_EQ(fd_net_is_dupe(7040, SBX_FDNET_CW, "N0CALL"), 1);
    /* a STATUS showing more than this node holds is answered (asked for) */
    {
        uint8_t m[SBX_FDNET_MSG_MAX], s[SBX_FDNET_MSG_MAX];
        int len;

        CHECK(sbx_fdnet_log_in(peer, 1750000060u, 7031, SBX_FDNET_CW, "K1ABC", "1D", "DX", m, sizeof m) > 0);
        len = sbx_fdnet_status_in(peer, s, sizeof s);
        CHECK(len > 0);
        hear(s, len);
    }
    sent_n = 0;
    fd_net_poll(7100);
    CHECK_EQ(sent_n, 1);                /* the ask for 7-2 */
    peer_hears(0);
    fd_net_poll(7200);
    CHECK_EQ(fd_net_is_dupe(7040, SBX_FDNET_CW, "K1ABC"), 1);
    CHECK_EQ(peer_holds(7, &top), 2);
    /* stopped: nothing more read or sent */
    fd_net_stop();
    sent_n = 0;
    hear((const uint8_t *)"S\x05", 2);
    fd_net_poll(20000);
    CHECK_EQ(sent_n, 0);
}

static void logging(void)
{
    char t[80];
    int st;

    fresh();
    fd_net_start(3, &io, 0);
    sent_n = 0;
    /* logged at once: no wait after the start */
    CHECK_EQ(fd_net_log(1750000000u, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(sent_n, 1);                /* broadcast at once */
    /* a dupe: logged, said */
    CHECK_EQ(fd_net_is_dupe(14070, SBX_FDNET_CW, "K1ABC"), 1);
    CHECK_EQ(fd_net_log(1750000010u, 14070, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 1);
    /* another band, another mode: not */
    CHECK_EQ(fd_net_log(1750000020u, 7030, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_log(1750000030u, 14250, SBX_FDNET_PHONE, "K1ABC", "2A", "CT"), 0);
    /* not valid */
    CHECK_EQ(fd_net_log(1750000040u, 10000, SBX_FDNET_CW, "K1ABC", "2A", "CT"), -2);
    CHECK_EQ(fd_net_log(1750000040u, 14025, -1, "K1ABC", "2A", "CT"), -2);
    CHECK_EQ(fd_net_log(1750000040u, 14025, 3, "K1ABC", "2A", "CT"), -2);
    CHECK_EQ(sent_n, 4);
    /* each own entry's number to the card */
    CHECK_EQ(card_node, 3);
    CHECK_EQ(card_last, 4u);
    /* the rows, newest first */
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-4  14.250 PH  K1ABC 2A CT");
    CHECK_EQ(st, 1);
    CHECK_EQ(fd_net_row(2, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-2  14.070 CW  K1ABC 2A CT  DUPE");
    CHECK_EQ(st, 0);
    CHECK_EQ(fd_net_row(4, t, sizeof t, &st), 0);
    CHECK_EQ(fd_net_row(-1, t, sizeof t, &st), 0);
    /* struck out: the newest of ours that is not */
    sent_n = 0;
    CHECK_EQ(fd_net_strike_last(), 0);
    CHECK_EQ(sent_n, 1);
    CHECK_EQ(card_last, 5u);
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-5  VOID 3-4");
    CHECK_EQ(st, 2);
    CHECK_EQ(fd_net_row(1, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-4  14.250 PH  K1ABC 2A CT  VOID");
    CHECK_EQ(st, -1);
    CHECK_EQ(fd_net_strike_last(), 0);  /* then 3-3 */
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-6  VOID 3-3");
    CHECK_EQ(fd_net_strike_last(), 0);  /* 3-2 */
    CHECK_EQ(fd_net_strike_last(), 0);  /* 3-1 */
    CHECK_EQ(fd_net_strike_last(), -4); /* none left */
}

/* the log full: refused, said, the radio goes on */
static void full(void)
{
    char call[13];
    int r = 0, k;

    fresh();
    fd_net_start(2, &io, 0);
    for (k = 0; k < 1100 && (r = (format(call, sizeof call, "K%dA%c%c", k % 10, 'A' + k / 10 % 26, 'A' + k / 260),
                                  fd_net_log(1750000000u + (uint32_t)k, 14025, SBX_FDNET_CW, call, "1A", "DX"))) >= 0;
         k++)
        ;
    CHECK_EQ(r, -1);
    CHECK(k >= 32);
}

/* the radio restarted (RAM gone) while the others hold its contacts: its
 * next contact is numbered after them, from the card, before anything is
 * heard, and the others take it; without the card's number it would be
 * numbered 1 again and they would drop it as a repeat */
static void numbered_on_after_restart(void)
{
    char t[80];
    uint32_t top;
    int st, from;

    fresh();
    peer_start(5);
    CHECK_EQ(fd_net_start(3, &io, 0), 0);
    CHECK_EQ(fd_net_log(1750000000u, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_log(1750000100u, 7030, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_log(1750000200u, 14250, SBX_FDNET_PHONE, "N0CALL", "1D", "DX"), 0);
    peer_hears(0);
    CHECK_EQ(peer_holds(3, &top), 3);
    CHECK_EQ(card_last, 3u);

    power_off();                        /* the card kept: node 3, 3 */
    CHECK_EQ(fd_net_node(), 0);
    CHECK_EQ(fd_net_start(3, &io, 60000), 0);
    from = sent_n;
    CHECK_EQ(fd_net_log(1750003600u, 3550, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-4  3.550 CW  K1ABC 2A CT");
    peer_hears(from);
    CHECK_EQ(peer_holds(3, &top), 4);   /* taken, not dropped */
    CHECK_EQ(top, 4u);
    CHECK_EQ(card_last, 4u);

    /* another node's number on the card is not this one's */
    power_off();
    CHECK_EQ(fd_net_start(6, &io, 0), 0);
    CHECK_EQ(fd_net_log(1750007200u, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "6-1  14.025 CW  K1ABC 2A CT");
}

/* a full network queue loses messages; nothing breaks (STATUS asks again) */
static void send_full_ok(void)
{
    fresh();
    fd_net_start(2, &io, 0);
    send_full = 1;
    fd_net_poll(0);
    CHECK_EQ(fd_net_log(1750000000u, 3550, SBX_FDNET_CW, "K1ABC", "3A", "ENY"), 0);
    CHECK_EQ(fd_net_is_dupe(3550, SBX_FDNET_CW, "K1ABC"), 1);
    CHECK_EQ(sent_n, 0);
}

static void times(void)
{
    CHECK_EQ(fd_net_unix(2000, 1, 1, 0, 0, 0), 946684800u);
    CHECK_EQ(fd_net_unix(2024, 2, 29, 12, 0, 0), 1709208000u);
    CHECK_EQ(fd_net_unix(2026, 6, 27, 18, 0, 0), 1782583200u);    /* a Field Day's start */
    CHECK_EQ(fd_net_unix(2100, 3, 1, 0, 0, 1), 4107542401u);
    CHECK_EQ(fd_net_unix(1999, 12, 31, 23, 59, 59), 0u);
    CHECK_EQ(fd_net_unix(2026, 13, 1, 0, 0, 0), 0u);
    CHECK_EQ(fd_net_unix(2026, 6, 0, 0, 0, 0), 0u);
}

int main(void)
{
    modes();
    times();
    exchanges();
    lent_memory();
    start_and_status();
    logging();
    full();
    numbered_on_after_restart();
    send_full_ok();
    fresh();
#ifndef FDNET_REAL_LIB
    printf("test_fd_net: no PC build of shackbox-modes with sbx_fdnet_work_size (SBX_MODES_HOST_LIB): "
           "run on the stand-in\n");
#endif
    return check_done("test_fd_net");
}
