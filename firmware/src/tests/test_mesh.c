/* MESHCORE.BIN's files and link (apps/meshcore/mesh_card.c, mesh_net.c) with the
 * library's PC build and a made-up board behind a stand-in for the TCP
 * stream. Every name and key is made up; nothing real is contacted. */
#include <stdio.h>
#include "host.h"
#ifdef MESH_NO_LIB
int main(void)
{
    printf("test_mesh: not run: no PC build of the library with sbx_mesh_*\n");
    return check_done("test_mesh");
}
#else
#include "../lib/lib.h"
#include "../apps/dxc/dxc_cfg.c"
#undef is_key
#include "../apps/meshcore/mesh_card.c"
#include "../apps/meshcore/mesh_net.c"

/* ------------------------------------------------------------ the stream */

static enum tcp_stream_state st;
static uint8_t in[8192], heard[8192];
static int in_n, in_at, heard_n, opens, closes, cut, full, open_fails;
static char opened[64];

int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t utc)
{
    CHECK_EQ(secure, TCP_STREAM_PLAIN);
    opens++;
    snprintf(opened, sizeof opened, "%s:%u", host, port);
    if (open_fails) {
        st = TCPS_NO_MEM;
        return -1;
    }
    st = TCPS_OPENING;
    in_n = in_at = 0;
    return 0;
}
enum tcp_stream_state tcp_stream_state(int *err) { return st; }
const char *tcp_stream_name(enum tcp_stream_state s) { return s == TCPS_REFUSED ? "refused" : "some reason"; }
void tcp_stream_close(void) { closes++; st = TCPS_IDLE; }
int tcp_stream_read(uint8_t *out, int cap)
{
    int n = in_n - in_at;

    n = n > cap ? cap : n;
    n = cut && n > cut ? cut : n;
    memcpy(out, in + in_at, (unsigned)n);
    in_at += n;
    return n;
}

/* ------------------------------------------------------------ the board */

static int mute, refuse, queued, wrong;
static uint8_t last[256];
static int last_n;

static void say_frame(const uint8_t *f, int n)
{
    if (in_at == in_n)
        in_at = in_n = 0;
    in[in_n++] = '>';
    in[in_n++] = (uint8_t)n;
    in[in_n++] = (uint8_t)(n >> 8);
    memcpy(in + in_n, f, (unsigned)n);
    in_n += n;
}

static void board(const uint8_t *c, int n)
{
    uint8_t f[200];

    memset(f, 0, sizeof f);
    memcpy(last, c, (unsigned)n);
    last_n = n;
    if (mute)
        return;
    if (wrong) {
        memcpy(in, "HTTP/1.1 400 Bad Request\r\n\r\n", 28);
        in_n = 28, in_at = 0;
        return;
    }
    switch (c[0]) {
    case 22:                            /* the device: two channels */
        f[0] = 0x0D, f[1] = 12, f[2] = 175, f[3] = 2;
        say_frame(f, 82);
        break;
    case 1:                             /* itself */
        f[0] = 5;
        f[48] = 0xBD, f[49] = 0xE4, f[50] = 0x0D;       /* 910525 kHz */
        memcpy(f + 58, "My board", 8);
        say_frame(f, 66);
        break;
    case 6:
        say_frame(f, 1);
        break;
    case 31:
        f[0] = 0x12, f[1] = c[1];
        memcpy(f + 2, c[1] ? "#test" : "Public", 6);
        memset(f + 34, 0xAA, 16);
        say_frame(f, 50);
        break;
    case 4:
        f[0] = 2, f[1] = 1;
        say_frame(f, 5);
        memset(f, 0, sizeof f);
        f[0] = 3;
        memset(f + 1, 7, 32);
        f[33] = 1;
        memcpy(f + 100, "Anna", 4);
        say_frame(f, 148);
        memset(f, 0, sizeof f);
        f[0] = 4;
        say_frame(f, 5);
        break;
    case 10:
        if (!queued) {
            f[0] = 10;
            say_frame(f, 1);
            break;
        }
        queued--;
        f[0] = 0x11, f[1] = (uint8_t)-12, f[4] = 1, f[5] = 0xFF;
        f[7] = 100;
        memcpy(f + 11, "Bert: hi", 8);
        say_frame(f, 19);
        break;
    case 3:
        f[0] = refuse ? 1 : 0, f[1] = 2;
        say_frame(f, refuse ? 2 : 1);
        break;
    default:
        CHECK(!"a command nobody asked for");
    }
}

int tcp_stream_write(const uint8_t *data, int n)
{
    if (full)
        return n - 1;
    CHECK(n > 3 && data[0] == '<' && (data[1] | data[2] << 8) == n - 3);
    CHECK(heard_n + n < (int)sizeof heard);
    memcpy(heard + heard_n, data, (unsigned)n);
    heard_n += n;
    board(data + 3, n - 3);
    return n;
}

static uint32_t ms;
static void run(int steps)
{
    for (int i = 0; i < steps; i++) {
        ms += 20;
        mesh_net_step(ms, 1798000000u);
    }
}

static struct sbx_mesh_status status(void)
{
    struct sbx_mesh_status s;

    CHECK_EQ(sbx_mesh_status(mesh_net_work(), &s), 0);
    return s;
}

static void up(void)
{
    mesh_net_connect("192.168.1.50", 5000);
    CHECK_EQ(mesh_net_state(), MESH_OPENING);
    run(3);
    CHECK_EQ(heard_n, 0);               /* nothing before the connection stands */
    st = TCPS_OPEN;
    run(100);
    CHECK_EQ(mesh_net_state(), MESH_UP);
}

/* ------------------------------------------------------------ the tests */

static void test_cfg(void)
{
    struct mesh_cfg c, d;
    char t[MESH_CFG_MAX];
    int n;

    mesh_cfg_default(&c);
    CHECK(!c.host[0] && c.port == MESH_PORT_DEF && !c.on_open);     /* nothing connects by itself */
    CHECK(mesh_cfg_address(&c, " 192.168.1.50 "));
    CHECK_STR(c.host, "192.168.1.50");
    CHECK_EQ(c.port, MESH_PORT_DEF);
    CHECK(mesh_cfg_address(&c, "board.local:4403"));
    CHECK_STR(c.host, "board.local");
    CHECK_EQ(c.port, 4403);
    d = c;
    CHECK(!mesh_cfg_address(&c, "board.local:"));
    CHECK(!mesh_cfg_address(&c, "board.local:0"));
    CHECK(!mesh_cfg_address(&c, "board.local:65536"));
    CHECK(!mesh_cfg_address(&c, "board.local:12x"));
    CHECK(!mesh_cfg_address(&c, "a b"));
    CHECK(!mesh_cfg_address(&c, ""));
    CHECK(!mesh_cfg_address(&c, ":5000"));
    CHECK(!mesh_cfg_address(&c, "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"));
    CHECK(!memcmp(&c, &d, sizeof c));   /* a bad one changes nothing */
    c.on_open = 1;
    n = mesh_cfg_format(&c, t, sizeof t);
    CHECK(n > 0);
    mesh_cfg_parse(t, n, &d);
    CHECK(!strcmp(d.host, c.host) && d.port == 4403 && d.on_open == 1);
    for (int cap = 0; cap <= n; cap++)
        CHECK_EQ(mesh_cfg_format(&c, t, cap), 0);
    mesh_cfg_parse("HOST=x y\r\nPORT=99999\nAUTO=2\nWHAT=1\n\n", 38, &d);
    CHECK(!d.host[0] && d.port == MESH_PORT_DEF && !d.on_open);
}

static void test_link(void)
{
    struct sbx_mesh_message m;
    struct sbx_mesh_node nd;
    char name[33];

    CHECK(sbx_mesh_work_size() <= WORK_BYTES);
    CHECK_EQ(mesh_net_build(), 0);
    run(50);
    CHECK_EQ(opens, 0);                 /* OFF: nothing connects by itself */
    queued = 1;
    cut = 7;
    up();
    CHECK_STR(opened, "192.168.1.50:5000");
    CHECK_STR(status().name, "My board");
    CHECK_EQ(status().khz, 910525u);
    CHECK_EQ(status().channels, 2);
    CHECK(!sbx_mesh_channel(mesh_net_work(), 1, name) && !strcmp(name, "#test"));
    CHECK(!sbx_mesh_node(mesh_net_work(), 0, &nd) && !strcmp(nd.name, "Anna") && nd.kind == 1 && !nd.has_pos);
    CHECK_EQ(sbx_mesh_node(mesh_net_work(), 1, &nd), -1);
    CHECK_EQ(status().messages, 1);
    CHECK(!sbx_mesh_message(mesh_net_work(), 0, &m));
    CHECK(!strcmp(m.text, "Bert: hi") && m.channel == 1 && m.has_snr && m.snr4 == -12 && m.time == 100 && !m.mine);
    cut = 0;
    /* a text: once, only as asked */
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 0, 0, "hello", 5, 0), 0);          /* no time */
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 9, 0, "hello", 5, 1798000000u), 0);  /* no such channel */
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), SBX_MESH_DIRECT, 0, "hello", 5, 1798000000u), -1);
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 0, 0, "\xff\xfe", 2, 1798000000u), 0);
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 0, 0, "hello", 5, 1798000000u), 1);
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 0, 0, "again", 5, 1798000000u), 0);  /* one at a time */
    run(20);
    CHECK(last[0] == 10 || (last[0] == 3 && last_n == 7 + 5 && !memcmp(last + 7, "hello", 5)));
    CHECK_EQ(status().send, SBX_MESH_SEND_SENT);
    CHECK_EQ(status().messages, 2);
    CHECK(!sbx_mesh_message(mesh_net_work(), 0, &m) && m.mine && !strcmp(m.text, "hello"));
    refuse = 1;
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 0, 0, "no", 2, 1798000000u), 1);
    run(20);
    CHECK_EQ(status().send, SBX_MESH_SEND_REFUSED);
    CHECK_EQ(status().send_err, 2);
    refuse = 0;
    /* the board takes another program: said, and not fought */
    st = TCPS_CLOSED;
    opens = 0;
    run(400);
    CHECK_EQ(mesh_net_state(), MESH_CLOSED);
    CHECK_EQ(opens, 0);
    CHECK_EQ(status().messages, 2);     /* kept */
    /* what came before the end is still read */
    queued = 1;
    heard_n = 0;
    up();
    queued = 0;
    CHECK_EQ(status().messages, 3);
    /* asked and the link gone: sent or not, not known, and never again */
    mute = 1;
    CHECK_EQ(sbx_mesh_send(mesh_net_work(), 0, 0, "lost?", 5, 1798000000u), 1);
    run(5);
    CHECK_EQ(last[0], 3);
    st = TCPS_BROKEN;
    run(2);
    CHECK_EQ(mesh_net_state(), MESH_ERR);
    CHECK_STR(mesh_net_err(), "some reason");
    CHECK_EQ(status().send, SBX_MESH_SEND_UNSURE);
    mute = 0;
    heard_n = 0;
    up();
    for (int i = 0; i + 5 < heard_n; i++)
        CHECK(memcmp(heard + i, "lost?", 5));
    mesh_net_disconnect();
    CHECK_EQ(mesh_net_state(), MESH_OFF);
    CHECK_EQ(st, TCPS_IDLE);
}

static void test_failures(void)
{
    /* no answer, something that is no MeshCore board, half a frame, no way in */
    heard_n = 0;
    mute = 1;
    mesh_net_connect("h", 1);
    st = TCPS_OPEN;
    run(400);
    CHECK_EQ(mesh_net_state(), MESH_NO_ANSWER);
    CHECK_EQ(st, TCPS_IDLE);
    mute = 0;
    wrong = 1;
    mesh_net_connect("h", 1);
    st = TCPS_OPEN;
    run(400);
    CHECK(mesh_net_state() == MESH_NOT_IT || mesh_net_state() == MESH_NO_ANSWER);
    CHECK_EQ(st, TCPS_IDLE);
    wrong = 0;
    full = 1;
    mesh_net_connect("h", 1);
    st = TCPS_OPEN;
    run(4);
    CHECK_EQ(mesh_net_state(), MESH_ERR);
    full = 0;
    mesh_net_connect("h", 1);
    st = TCPS_REFUSED;
    run(2);
    CHECK_EQ(mesh_net_state(), MESH_ERR);
    CHECK_STR(mesh_net_err(), "refused");
    open_fails = 1;
    mesh_net_connect("h", 1);
    CHECK_EQ(mesh_net_state(), MESH_ERR);
    open_fails = 0;
    opens = 0;
    mesh_net_connect("", 1);
    CHECK_EQ(opens, 0);
}

static void test_file(void)
{
    static char t[MESH_FILE_MAX], t2[MESH_FILE_MAX];
    static struct sbx_mesh_message m, g;
    void *w = mesh_net_work();
    int n;

    sbx_mesh_clear(w);
    n = mesh_msgs_format(w, t, sizeof t);
    CHECK(n > 0 && t[0] == '#');
    CHECK_EQ(mesh_msgs_parse(w, t, n), 0);
    /* the most there can be: whole, and the same back */
    for (int i = 0; i < SBX_MESH_MESSAGES; i++) {
        memset(&m, 0, sizeof m);
        m.mine = (uint8_t)(i & 1);
        m.channel = i % 3 ? SBX_MESH_DIRECT : 254;
        if (i % 3)
            for (int k = 0; k < 6; k++)
                m.key[k] = (uint8_t)(i * 37 + k * 91);
        m.has_snr = (uint8_t)(i % 4 != 0);
        m.snr4 = m.has_snr ? (int8_t)(i * 5 - 128) : 0;
        m.time = 0xFFFFFFFFu - (uint32_t)i;
        memset(m.text, 'W', 164);
        m.text[3] = ',';                /* a comma in a text is text */
        CHECK_EQ(sbx_mesh_restore(w, &m), 0);
    }
    n = mesh_msgs_format(w, t, sizeof t);
    CHECK(n < (int)sizeof t);
    sbx_mesh_clear(w);
    CHECK_EQ(mesh_msgs_parse(w, t, n), SBX_MESH_MESSAGES);
    CHECK_EQ(mesh_msgs_format(w, t2, sizeof t2), n);
    CHECK(!memcmp(t, t2, (unsigned)n));
    CHECK(!sbx_mesh_message(w, 0, &g) && !memcmp(&g, &m, sizeof g));
    for (int cap = 0; cap < 600; cap += 7) {
        memset(t2, 'x', sizeof t2);
        CHECK(mesh_msgs_format(w, t2, cap) <= cap);
        CHECK_EQ(t2[cap], 'x');
    }
    /* lines that do not read are passed over */
    sbx_mesh_clear(w);
    {
        static const char bad[] = "in,c1,-,5,good\r\n"
                                  "in,c255,-,5,x\nin,c,-,5,x\nin,n01,-,5,x\nin,n01234567890g,-,5,x\nup,c1,-,5,x\n"
                                  "in,c1,129,5,x\nin,c1,-129,5,x\nin,c1,,5,x\nin,c1,-,4294967296,x\nin,c1,-,,x\n"
                                  "in,c1,-,5,\nin,c1,-,5\nin\n,,,,\n\n# a note\nout,n0123456789ab,-128,0,good too";

        CHECK_EQ(mesh_msgs_parse(w, bad, (int)sizeof bad - 1), 2);
        CHECK(!sbx_mesh_message(w, 1, &m) && !strcmp(m.text, "good") && !m.has_snr);
        CHECK(!sbx_mesh_message(w, 0, &m) && !strcmp(m.text, "good too") && m.snr4 == -128 && m.key[5] == 0xAB);
        for (int cut_at = 0; cut_at < (int)sizeof bad - 1; cut_at++)
            CHECK(mesh_msgs_parse(w, bad, cut_at) <= 2);
    }
    mesh_net_free();
    CHECK(mesh_net_work() == 0);
    mesh_net_step(ms, 0);
    mesh_net_connect("h", 1);
    CHECK_EQ(st, TCPS_IDLE);
}

int main(void)
{
    test_cfg();
    test_link();
    test_failures();
    test_file();
    return check_done("test_mesh");
}
#endif
