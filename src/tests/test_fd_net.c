/* MENU > DIGITAL > FIELD DAY's shared log (app/fd_net.c): the radio's mode
 * as the log's, the exchange typed, STATUS every 5 s, what is heard to the
 * library and its answers out, logging held while this node's own entries
 * come back from the others, striking out, the rows. shackbox-modes' fdnet
 * itself (numbering, gaps, dupes, the score, lossy networks of four nodes)
 * is tested there; here a stand-in with the same calls: entries in order
 * per node, a contact a dupe if the same call, band and mode counts
 * already. Fixtures: N0CALL, K1ABC. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "shackbox_fdnet.h"
#include "../app/fd_net.c"

/* -- the library's stand-in */
#define FAKE_N 64
static struct sbx_fdnet_entry fe[FAKE_N];
static int fe_n, fake_node, inits, statuses;

static int band_of(uint32_t khz)
{
    return khz >= 7000 && khz <= 7300 ? 40 : khz >= 14000 && khz <= 14350 ? 20 : khz >= 3500 && khz <= 4000 ? 80 : 0;
}

int sbx_fdnet_init(int node)
{
    inits++;
    if (node < 1 || node > 255)
        return -2;
    fake_node = node;
    fe_n = 0;
    return 0;
}

static uint32_t have(int node)
{
    uint32_t m = 0;

    for (int i = 0; i < fe_n; i++)
        if (fe[i].node == node && fe[i].seq > m)
            m = fe[i].seq;
    return m;
}

static void restate(void)
{
    for (int i = 0; i < fe_n; i++) {
        if (fe[i].kind)
            continue;
        fe[i].state = 1;
        for (int j = 0; j < fe_n; j++)
            if (fe[j].kind == 1 && fe[j].void_node == fe[i].node && fe[j].void_seq == fe[i].seq)
                fe[i].state = -1;
    }
    for (int i = 0; i < fe_n; i++)
        for (int j = 0; j < i && fe[i].state == 1; j++)
            if (!fe[j].kind && fe[j].state == 1 && !strcmp(fe[j].call, fe[i].call) && fe[j].mode == fe[i].mode &&
                band_of(fe[j].khz) == band_of(fe[i].khz))
                fe[i].state = 0;
}

static int put(const struct sbx_fdnet_entry *e, uint8_t *out, int cap)
{
    if (fe_n == FAKE_N)
        return -1;
    fe[fe_n++] = *e;
    restate();
    if (cap < (int)sizeof *e + 1)
        return -4;
    out[0] = 'E';
    memcpy(out + 1, e, sizeof *e);
    return (int)sizeof *e + 1;
}

int sbx_fdnet_is_dupe(uint32_t khz, int mode, const char *call)
{
    if (!band_of(khz) || !call || !call[0])
        return -2;
    for (int i = 0; i < fe_n; i++)
        if (!fe[i].kind && fe[i].state == 1 && !strcmp(fe[i].call, call) && fe[i].mode == mode &&
            band_of(fe[i].khz) == band_of(khz))
            return 1;
    return 0;
}

int sbx_fdnet_log(uint32_t time, uint32_t khz, int mode, const char *call, const char *class_, const char *section,
                  uint8_t *out, int cap)
{
    struct sbx_fdnet_entry e;

    if (!band_of(khz) || !call[0] || strlen(call) > 12 || strlen(class_) > 4 || strlen(section) > 4)
        return -2;
    memset(&e, 0, sizeof e);
    e.node = fake_node;
    e.seq = have(fake_node) + 1;
    e.time = time;
    e.khz = khz;
    e.mode = mode;
    strcpy(e.call, call);
    strcpy(e.class_, class_);
    strcpy(e.section, section);
    return put(&e, out, cap);
}

int sbx_fdnet_void(int node, uint32_t seq, uint8_t *out, int cap)
{
    struct sbx_fdnet_entry e;

    memset(&e, 0, sizeof e);
    e.node = fake_node;
    e.seq = have(fake_node) + 1;
    e.kind = 1;
    e.void_node = node;
    e.void_seq = seq;
    return put(&e, out, cap);
}

int sbx_fdnet_status(uint8_t *out, int cap)
{
    statuses++;
    if (cap < 2)
        return -4;
    out[0] = 'S';
    out[1] = (uint8_t)fake_node;
    return 2;
}

/* 'E' + an entry: kept if it is its node's next; 'S': answered with 'R' */
void sbx_fdnet_receive(const uint8_t *msg, int len, sbx_fdnet_send_fn send, void *ctx)
{
    struct sbx_fdnet_entry e;

    if (len == (int)sizeof e + 1 && msg[0] == 'E') {
        memcpy(&e, msg + 1, sizeof e);
        if (e.seq == have(e.node) + 1 && fe_n < FAKE_N) {
            fe[fe_n++] = e;
            restate();
        }
    } else if (len == 2 && msg[0] == 'S') {
        static const uint8_t r[2] = { 'R', 0 };

        send(ctx, r, 2);
    }
}

void sbx_fdnet_tally(struct sbx_fdnet_tally *t)
{
    memset(t, 0, sizeof *t);
    t->entries = (uint32_t)fe_n;
}

int sbx_fdnet_entry(int i, struct sbx_fdnet_entry *out)
{
    if (i < 0 || i >= fe_n)
        return 0;
    *out = fe[i];
    return 1;
}

/* -- the network's stand-in: what was sent, what is to be heard */
static uint8_t sent[16][128];
static int sent_len[16], sent_n, send_full;
static uint8_t heard[16][128];
static int heard_len[16], heard_rd, heard_wr;

static int fake_send(const void *p, int len)
{
    if (send_full || sent_n == 16)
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

/* another node's entry, as it would come */
static void hear_entry(int node, uint32_t seq, uint32_t khz, int mode, const char *call)
{
    struct sbx_fdnet_entry e;
    uint8_t m[1 + sizeof e];

    memset(&e, 0, sizeof e);
    e.node = node;
    e.seq = seq;
    e.khz = khz;
    e.mode = mode;
    strcpy(e.call, call);
    strcpy(e.class_, "1D");
    strcpy(e.section, "DX");
    m[0] = 'E';
    memcpy(m + 1, &e, sizeof e);
    hear(m, (int)sizeof m);
}

static const struct fd_net_io io = { fake_send, fake_recv };

static void fresh(void)
{
    memset(&n, 0, sizeof n);
    fe_n = fake_node = inits = statuses = 0;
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
    static const struct { const char *in, *cls, *sec; } good[] = {
        { "2A CT", "2A", "CT" }, { "2a ct", "2A", "CT" }, { "12F  ENY", "12F", "ENY" }, { " 1D DX ", "1D", "DX" },
        { "3B WCF", "3B", "WCF" }, { "99E NNY", "99E", "NNY" },
    };
    static const char *const bad[] = {
        "", "2A", "2ACT", "A CT", "0A CT", "05A CT", "2G CT", "2A C", "2A CTXYZ", "123A CT", "2A C1", "2A CT X", 0,
    };
    char c[FD_NET_EXCH_MAX + 1], s[FD_NET_EXCH_MAX + 1];

    for (int i = 0; i < (int)(sizeof good / sizeof good[0]); i++) {
        CHECK_EQ(fd_net_exch(good[i].in, c, s), 1);
        CHECK_STR(c, good[i].cls);
        CHECK_STR(s, good[i].sec);
    }
    for (int i = 0; i < (int)(sizeof bad / sizeof bad[0]); i++) {
        CHECK_EQ(fd_net_exch(bad[i], c, s), 0);
        CHECK_STR(c, "");
        CHECK_STR(s, "");
    }
}

static void start_and_status(void)
{
    fresh();
    CHECK_EQ(fd_net_node(), 0);
    CHECK_EQ(fd_net_log(0, 0, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), -3);
    CHECK_EQ(fd_net_strike_last(0), -3);
    fd_net_poll(0);
    CHECK_EQ(sent_n, 0);                /* not started: nothing */
    CHECK_EQ(fd_net_start(0, &io, 1000), -2);
    CHECK_EQ(fd_net_start(256, &io, 1000), -2);
    CHECK_EQ(fd_net_node(), 0);
    CHECK_EQ(fd_net_start(3, &io, 1000), 0);
    CHECK_EQ(fd_net_node(), 3);
    /* a STATUS at once, then every 5 s */
    fd_net_poll(1000);
    CHECK_EQ(sent_n, 1);
    CHECK_EQ(sent[0][0], 'S');
    for (uint32_t t = 1100; t < 1000 + FD_NET_STATUS_MS; t += 100)
        fd_net_poll(t);
    CHECK_EQ(sent_n, 1);
    fd_net_poll(1000 + FD_NET_STATUS_MS);
    CHECK_EQ(sent_n, 2);
    /* what is heard goes to the library; its answers out */
    hear((const uint8_t *)"S\x05", 2);
    fd_net_poll(7000);
    CHECK_EQ(sent_n, 3);
    CHECK_EQ(sent[2][0], 'R');
    /* stopped: nothing more read or sent */
    fd_net_stop();
    hear((const uint8_t *)"S\x05", 2);
    fd_net_poll(20000);
    CHECK_EQ(sent_n, 3);
    /* open again: the log kept, a STATUS at once, what was heard meanwhile read */
    CHECK_EQ(fd_net_resume(&io, 30000), 3);
    CHECK_EQ(inits, 1);
    fd_net_poll(30000);
    CHECK_EQ(sent_n, 5);                /* the answer to the S heard, and our STATUS */
    /* never started: nothing to resume */
    fresh();
    CHECK_EQ(fd_net_resume(&io, 0), 0);
    fd_net_poll(0);
    CHECK_EQ(sent_n, 0);
}

static void logging(void)
{
    char t[80];
    int st;

    fresh();
    fd_net_start(3, &io, 0);
    /* waits FD_NET_SETTLE_MS after the start */
    CHECK_EQ(fd_net_settling(0), 1);
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS - 1, 0, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), -5);
    CHECK_EQ(fe_n, 0);
    CHECK_EQ(fd_net_settling(FD_NET_SETTLE_MS), 0);
    sent_n = 0;
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 1750000000u, 14025, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(sent_n, 1);
    CHECK_EQ(sent[0][0], 'E');          /* broadcast at once */
    /* a dupe: logged, said */
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 14070, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 1);
    /* another band, another mode: not */
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 7030, SBX_FDNET_CW, "K1ABC", "2A", "CT"), 0);
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 14250, SBX_FDNET_PHONE, "K1ABC", "2A", "CT"), 0);
    /* not valid */
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 10000, SBX_FDNET_CW, "K1ABC", "2A", "CT"), -2);
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 14025, -1, "K1ABC", "2A", "CT"), -2);
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 14025, 3, "K1ABC", "2A", "CT"), -2);
    CHECK_EQ(fe_n, 4);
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
    CHECK_EQ(fd_net_strike_last(FD_NET_SETTLE_MS), 0);
    CHECK_EQ(sent_n, 1);
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-5  VOID 3-4");
    CHECK_EQ(st, 2);
    CHECK_EQ(fd_net_row(1, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-4  14.250 PH  K1ABC 2A CT  VOID");
    CHECK_EQ(st, -1);
    CHECK_EQ(fd_net_strike_last(FD_NET_SETTLE_MS), 0);     /* then 3-3 */
    CHECK_EQ(fd_net_row(0, t, sizeof t, &st), 1);
    CHECK_STR(t, "3-6  VOID 3-3");
    /* the first's dupe stays a dupe; strike the first out and it counts */
    CHECK_EQ(fd_net_strike_last(FD_NET_SETTLE_MS), 0);     /* 3-2 */
    CHECK_EQ(fd_net_strike_last(FD_NET_SETTLE_MS), 0);     /* 3-1 */
    CHECK_EQ(fd_net_strike_last(FD_NET_SETTLE_MS), -4);    /* none left */
    /* the log full */
    fresh();
    fd_net_start(1, &io, 0);
    fe_n = FAKE_N;
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 14025, SBX_FDNET_CW, "N0CALL", "1A", "DX"), -1);
}

/* the radio restarted: the others send back what this node logged before;
 * logging waits until that has stopped coming for FD_NET_SETTLE_MS, so a
 * new contact is numbered after them */
static void settles_after_restart(void)
{
    uint32_t t = 0;

    fresh();
    fd_net_start(3, &io, 0);
    for (uint32_t s = 1; s <= 3; s++) {
        t += 4000;
        hear_entry(3, s, 14025 + s, SBX_FDNET_CW, "K1ABC");
        fd_net_poll(t);
        CHECK_EQ(fd_net_settling(t), 1);
        CHECK_EQ(fd_net_log(t, 0, 7040, SBX_FDNET_CW, "N0CALL", "1A", "DX"), -5);
    }
    /* someone else's entries do not hold it */
    hear_entry(7, 1, 14100, SBX_FDNET_CW, "N0CALL");
    fd_net_poll(t + 6000);
    CHECK_EQ(fd_net_settling(t + FD_NET_SETTLE_MS - 1), 1);
    CHECK_EQ(fd_net_settling(t + FD_NET_SETTLE_MS), 0);
    CHECK_EQ(fd_net_log(t + FD_NET_SETTLE_MS, 0, 7040, SBX_FDNET_CW, "N0CALL", "1A", "DX"), 0);
    CHECK_EQ(fe[fe_n - 1].seq, 4u);     /* after the three it had */
    CHECK_EQ(fe[fe_n - 1].node, 3);
    /* its own new entry does not hold logging again */
    CHECK_EQ(fd_net_settling(t + FD_NET_SETTLE_MS), 0);
    hear((const uint8_t *)"S\x07", 2);
    fd_net_poll(t + FD_NET_SETTLE_MS + 10);
    CHECK_EQ(fd_net_settling(t + FD_NET_SETTLE_MS + 10), 0);
}

/* a full network queue loses messages; nothing breaks (STATUS asks again) */
static void send_full_ok(void)
{
    fresh();
    fd_net_start(2, &io, 0);
    send_full = 1;
    fd_net_poll(0);
    CHECK_EQ(fd_net_log(FD_NET_SETTLE_MS, 0, 3550, SBX_FDNET_CW, "K1ABC", "3A", "ENY"), 0);
    CHECK_EQ(fe_n, 1);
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
    start_and_status();
    logging();
    settles_after_restart();
    send_full_ok();
    return check_done("test_fd_net");
}
