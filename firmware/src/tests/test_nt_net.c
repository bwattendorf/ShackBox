/* Network Terminal mode end to end, on the PC, against fake servers
 * written here on 127.0.0.1 (real UDP sockets; nothing leaves the PC):
 *   - the link: the firmware's own clients (hs_net.c for DMR Homebrew,
 *     YSF and M17; dextra.h's for DExtra) log in to a fake DMR master
 *     that checks the SHA-256 challenge answer against the password, a
 *     fake YSF and M17 reflector, a fake DExtra reflector;
 *   - the microphone to the network: a made-up voice at 48 kHz through
 *     nt_mic (to 8 kHz), nt_enc (the network's encoder) and nt_tx (its
 *     packets) out of the socket, read back by the fake server and decoded
 *     there with the radio's own decoders: every 20 ms frame there, our
 *     call and IDs, the sound at about its level;
 *   - the network to the speaker: the fake server talks (another call),
 *     the firmware's receive path (hs_net.c, or DExtra's dvstream as
 *     hotspot.c runs it) plays it to call_rx_frame, decoded here as the voc
 *     task does: the sound, the call display's messages, the heard list;
 *   - half duplex: nothing played while we talk (nt_talking);
 *   - the DMR password: HOTSPOT.TXT's (hs_card_dmr_plain) in place of the
 *     typed one, never in a packet (only its SHA-256 answer), never in the
 *     log, registered with log_secret; a wrong one refused.
 * Call signs, IDs and the password are placeholders (W1BAW, N0CALL,
 * 1234567, "passw0rd-test"). */
#include <math.h>
#include <stdio.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include "host.h"
#include "c2dec.h"
#include "rtos.h"                       /* the counted heap hs_net lends from */
#include "../app/hs_net.c"
#include "../app/nt_core.h"
#include "../app/nt_mic.h"
#include "../app/nt_enc.h"
#include "../app/nt_tx.h"
#include "../app/dextra.h"
#include "../app/dvstream.h"
#include "../app/sha256.h"

#define PASS "passw0rd-test"
#define MY_ID 1234567u
#define TG 91u

/* ------------------------------------------------------------ the firmware's surroundings */
struct gps_state gps;
static int we_talk;
int nt_talking(void) { return we_talk; }
static char card_pw[24];
const char *hs_card_dmr_own(const char *host) { (void)host; return 0; }
const char *hs_card_dmr_plain(void) { return card_pw[0] ? card_pw : 0; }
static char secret[64];
void log_secret(int slot, const char *t)
{
    CHECK_EQ(slot, LOG_SECRET_HOTSPOT);
    format(secret, sizeof secret, "%s", t ? t : "");
}

/* the speaker: the voc task's decoders */
static ambe_decoder spk_ad;
static c2dec_t spk_cd;
static double spk_sq;
static int spk_frames;
static void speaker(int codec, const uint8_t *b, int n)
{
    int16_t pcm[AMBE_N];

    if (codec == 1)
        ambe_dec_frame(&spk_ad, b, pcm);
    else if (codec == 2)
        ambe_dec_frame_dstar(&spk_ad, b, pcm);
    else if (codec == 4 && n == 9 && b[8])
        c2dec_decode(&spk_cd, b, pcm);
    else
        return;
    for (int i = 0; i < AMBE_N; i++)
        spk_sq += (double)pcm[i] * pcm[i];
    spk_frames++;
}
void (*call_rx_frame)(int codec, const uint8_t *b, int n) = speaker;
static int posts[8], posted_call, not_net;      /* not_net: posts not marked as the network's */
int call_rx_post(int type, const uint8_t *p, int n)
{
    not_net += !(type & CALL_POST_NET);
    type &= ~CALL_POST_NET;
    if (type >= 0 && type < 8)
        posts[type]++;
    if (type == CI_TEXT && n >= 2 + 6 && p[1] == CALL_T_SRC && !memcmp(p + 2, "N0CALL", 6))
        posted_call++;
    return 1;
}
int call_rx_active(void) { return 0; }

/* ------------------------------------------------------------ sockets */
static int ss = -1, cs = -1;            /* the fake server's, the radio's */
static struct sockaddr_in s_addr, c_addr;
static uint32_t now = 1000;

static int udp_on_loopback(struct sockaddr_in *a)
{
    int fd = socket(AF_INET, SOCK_DGRAM, 0), big = 1 << 20;
    socklen_t l = sizeof *a;

    memset(a, 0, sizeof *a);
    a->sin_family = AF_INET;
    a->sin_addr.s_addr = htonl(INADDR_LOOPBACK);        /* 127.0.0.1 only */
    if (fd < 0 || bind(fd, (struct sockaddr *)a, sizeof *a) || getsockname(fd, (struct sockaddr *)a, &l))
        return -1;
    setsockopt(fd, SOL_SOCKET, SO_RCVBUF, &big, sizeof big);
    fcntl(fd, F_SETFL, O_NONBLOCK);
    return fd;
}

static int sockets(void)
{
    ss = udp_on_loopback(&s_addr);
    cs = udp_on_loopback(&c_addr);
    return ss >= 0 && cs >= 0 && !connect(cs, (struct sockaddr *)&s_addr, sizeof s_addr);
}

static int c_sent;
static void c_send(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    CHECK_EQ(send(cs, p, (size_t)n, 0), n);
    c_sent++;
}

static void s_send(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    CHECK_EQ(sendto(ss, p, (size_t)n, 0, (struct sockaddr *)&c_addr, sizeof c_addr), n);
}

/* ------------------------------------------------------------ the fake servers */
static struct {
    int net;
    uint32_t id;                        /* DMR: the repeater ID logged in */
    int logins, naks, leaks, hdr, end, frames, bad_ids;
    char src[12];
    double sq;
    ambe_decoder ad;
    c2dec_t cd;
    int16_t pcm[AMBE_N];
} srv;
static const uint8_t chal[4] = { 0x12, 0x34, 0x56, 0x78 };

static uint32_t be32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static void heard_pcm(void)
{
    for (int i = 0; i < AMBE_N; i++)
        srv.sq += (double)srv.pcm[i] * srv.pcm[i];
    srv.frames++;
}

static void reply(const char *tag, const uint8_t *tail, int n)
{
    uint8_t b[32];
    int t = (int)strlen(tag);

    memcpy(b, tag, (unsigned)t);
    if (n)
        memcpy(b + t, tail, (unsigned)n);
    s_send(0, b, t + n);
}

static void dmr_server(const uint8_t *p, int n)
{
    uint8_t id4[4];

    if (n >= 8)
        memcpy(id4, p + 4, 4);
    if (n == 8 && !memcmp(p, "RPTL", 4)) {
        srv.id = be32(p + 4);
        reply("RPTACK", chal, 4);
    } else if (n == 40 && !memcmp(p, "RPTK", 4)) {
        struct sha256 h;
        uint8_t want[32];

        sha256_init(&h);
        sha256_add(&h, chal, 4);
        sha256_add(&h, PASS, (uint32_t)strlen(PASS));
        sha256_end(&h, want);
        if (!memcmp(p + 8, want, 32)) {
            reply("RPTACK", id4, 4);
        } else {
            srv.naks++;
            reply("MSTNAK", id4, 4);
        }
    } else if (n == 302 && !memcmp(p, "RPTC", 4)) {
        srv.logins++;
        CHECK(!memcmp(p + 8, "W1BAW   ", 8));
        reply("RPTACK", id4, 4);
    } else if (n > 8 && !memcmp(p, "RPTO", 4)) {
        reply("RPTACK", id4, 4);
    } else if (n == 11 && !memcmp(p, "RPTPING", 7)) {
        reply("MSTPONG", p + 7, 4);
    } else if (n == HBP_DMRD_LEN && !memcmp(p, "DMRD", 4)) {
        struct hbp_dmrd d;
        uint32_t v, src = 0, dst = 0;
        int group = 0;
        uint8_t f[3][9];

        if (hbp_parse(p, n, srv.id, &v, &d) != HBP_DMRD)
            return;
        srv.bad_ids += d.src != MY_ID || d.dst != TG || d.rptr != srv.id || d.slot != 2;
        switch (hs_dmr_rx(d.burst, d.frame_type, d.dtype, f, &src, &dst, &group)) {
        case HSD_HEADER: srv.hdr++; srv.bad_ids += src != MY_ID || dst != TG || !group; break;
        case HSD_TERM: srv.end++; break;
        case HSD_VOICE:
            for (int i = 0; i < 3; i++) {
                ambe_dec_frame(&srv.ad, f[i], srv.pcm);
                heard_pcm();
            }
            break;
        default: break;
        }
    }
}

static void ysf_server(const uint8_t *p, int n)
{
    if (n == YSFN_POLL_LEN && !memcmp(p, "YSFP", 4)) {
        reply("YSFP", (const uint8_t *)"TEST ROOM ", 10);
    } else if (n == YSFN_DATA_LEN && !memcmp(p, "YSFD", 4)) {
        char room[YSFN_CALL + 1], src[11];
        struct ysfn_data d;
        uint8_t v[5][9];
        int h, t, got;

        if (ysfn_parse(p, n, room, &d) != YSFN_DATA)
            return;
        format(srv.src, sizeof srv.src, "%s", d.src);
        srv.end += d.end;
        got = hs_ysf_rx(hs_ysf_rx_get(), d.frame, v, src, &h, &t);
        srv.hdr += h;
        for (int i = 0; i < got; i++) {
            ambe_dec_frame(&srv.ad, v[i], srv.pcm);
            heard_pcm();
        }
    }
}

static void m17_server(const uint8_t *p, int n)
{
    struct m17n_stream s;

    if (n == M17N_CONN_LEN && !memcmp(p, "CONN", 4)) {
        reply("ACKN", 0, 0);
    } else if (m17n_parse(p, n, &s) == M17N_STREAM) {
        hs_m17_src(s.lich, srv.src);
        srv.hdr += s.fn == 0;
        srv.end += s.last;
        for (int i = 0; i < 2; i++) {
            c2dec_decode(&srv.cd, s.payload + 8 * i, srv.pcm);
            heard_pcm();
        }
    }
}

static void dextra_server(const uint8_t *p, int n)
{
    char call8[DEXTRA_CALL_LEN + 1];
    struct dsvt v;

    dextra_call8("W1BAW", call8);
    if (n == DEXTRA_LINK_LEN && p[9] != ' ') {
        uint8_t b[DEXTRA_REPLY_LEN];

        memcpy(b, p, 10);
        memcpy(b + 10, "ACK", 4);
        s_send(0, b, sizeof b);
    } else if (n == DEXTRA_POLL_LEN) {
        s_send(0, p, n);
    } else {
        switch (dextra_parse(p, n, call8, 'C', &v)) {
        case DX_HEADER:
            srv.hdr++;
            memcpy(srv.src, v.hdr + 27, 8);
            srv.src[8] = 0;
            break;
        case DX_VOICE:
            srv.end += v.last;
            ambe_dec_frame_dstar(&srv.ad, v.ambe, srv.pcm);
            heard_pcm();
            break;
        default: break;
        }
    }
}

static int contains(const uint8_t *p, int n, const char *s)
{
    int k = (int)strlen(s);

    for (int i = 0; i + k <= n; i++)
        if (!memcmp(p + i, s, (unsigned)k))
            return 1;
    return 0;
}

static void server_pump(void)
{
    uint8_t b[512];
    ssize_t n;

    while ((n = recv(ss, b, sizeof b, 0)) > 0) {
        srv.leaks += contains(b, (int)n, PASS);
        switch (srv.net) {
        case HSN_DMR: dmr_server(b, (int)n); break;
        case HSN_YSF: ysf_server(b, (int)n); break;
        case HSN_M17: m17_server(b, (int)n); break;
        case HSN_DEXTRA: dextra_server(b, (int)n); break;
        }
    }
}

/* ------------------------------------------------------------ the radio's side */
static struct dxl lk;                   /* DExtra: as hotspot.c runs it */
static struct dvstream ds;

static void radio_pump(void)
{
    uint8_t b[512], out[HS_NET_OUT_MAX];
    ssize_t n;
    int k;

    while ((n = recv(cs, b, sizeof b, 0)) > 0) {
        if (srv.net != HSN_DEXTRA) {
            hs_net_datagram(b, (int)n, now);
        } else {
            struct dsvt v;
            enum dextra_kind kind = dextra_parse(b, (int)n, lk.call8, lk.mod, &v);

            dxl_heard(&lk, now, kind);
            if (kind == DX_HEADER)
                dvs_header(&ds, now, v.id, v.hdr);
            else if (kind == DX_VOICE)
                dvs_voice(&ds, now, v.id, v.seq, v.last, v.ambe, v.slow);
        }
    }
    if (srv.net != HSN_DEXTRA) {
        while ((k = hs_net_step(now, 1, out)) > 0)
            c_send(0, out, k);
        hs_net_play(now);
    } else {
        uint8_t f[9];
        enum dvs_out r;

        while ((k = dxl_step(&lk, now, 1, out)) > 0)
            c_send(0, out, k);
        while ((r = dvs_tick(&ds, now, f)) != DVS_NOTHING)
            if (r != DVS_MUTE && !we_talk)
                speaker(2, f, 9);
    }
}

static int linked(void)
{
    const char *why;
    uint32_t at;

    return srv.net == HSN_DEXTRA ? lk.state == DXL_LINKED : hs_net_link(&why, &at) == 2;
}

static void settings_for(struct settings *s, const char *typed_pass)
{
    memset(s, 0, sizeof *s);
    s->dmr_id = MY_ID;
    s->hsx_essid = 1;
    s->hsx_slot = 2;
    s->hsx_cc = 1;
    s->hsx_tg = TG;
    s->hsx_mod = 'C';
    format(s->hsx_pass, sizeof s->hsx_pass, "%s", typed_pass);
}

static int link_up(int net)
{
    struct settings s;
    const char *why;

    memset(&srv, 0, sizeof srv);
    srv.net = net;
    ambe_dec_init(&srv.ad);
    c2dec_init(&srv.cd);
    if (net == HSN_DEXTRA) {
        char call8[DEXTRA_CALL_LEN + 1];

        dextra_call8("W1BAW", call8);
        dxl_init(&lk);
        dvs_init(&ds);
        dxl_want(&lk, 1, call8, 'C');
    } else {
        settings_for(&s, "");
        CHECK_EQ(hs_net_init(), 0);      /* its state lent from the heap */
        hs_net_configure(net, &s, "W1BAW", 1, &why);
        CHECK_STR(why, "");
    }
    for (int i = 0; i < 400 && !linked(); i++, now += 10) {
        radio_pump();
        server_pump();
    }
    radio_pump();
    return linked();
}

/* ------------------------------------------------------------ the voice */
static double voice(double t)
{
    double s = 0;

    for (int k = 1; k * 140 < 3600; k++) {
        double f = k * 140, a = 1.0 / (1 + pow((f - 600) / 200, 2)) + 0.5 / (1 + pow((f - 1700) / 300, 2));

        s += a * sin(2 * M_PI * f * t + k);
    }
    return 4000 * s;
}

static double voice_rms(void)
{
    double sq = 0;

    for (int i = 0; i < 8000; i++)
        sq += voice(i / 8000.0) * voice(i / 8000.0);
    return sqrt(sq / 8000);
}

static ambe_encoder ae;
static struct c2enc ce;

/* the PTT held 1 s: the microphone (48 kHz) to the fake server */
static void talk_up(int net, const char *name)
{
    static struct nt_tx tx;
    struct nt_core c;
    struct nt_ctx x;
    struct nt_tx_ctx t;
    struct nt_dec d;
    struct nt_enc e;
    uint8_t f[9];
    int n, frames = 0;
    double lv;

    memset(&x, 0, sizeof x);
    x.net = (uint8_t)net;
    x.linked = (uint8_t)linked();
    format(x.call, sizeof x.call, "%s", "W1BAW");
    x.dmr_id = MY_ID;
    x.tg = TG;
    memset(&t, 0, sizeof t);
    t.net = (uint8_t)net;
    format(t.call, sizeof t.call, "%s", "W1BAW");
    format(t.ref, sizeof t.ref, "%s", "XRF012");
    t.mod = 'C';
    t.src = MY_ID;
    t.dst = TG;
    t.rptr = hs_dmr_hotspot_id(MY_ID, 1);  /* as hs_net's login */
    t.slot = 2;
    t.cc = 1;
    nt_core_init(&c);
    c.on = c.unlocked = 1;
    CHECK_EQ(nt_core_ptt(&c, 1, now, 1, &x), NTA_START);
    nt_dec_init(&d);
    nt_enc_start(&e, nt_codec_of_net(net), &ae, &ce);
    nt_tx_begin(&tx, &t, 0x4242);
    we_talk = 1;
    c_sent = 0;
    for (int i = 0; i < 48000; i++) {
        int16_t s8;

        if (nt_dec_put(&d, (int16_t)voice(i / 48000.0), &s8) && (n = nt_enc_put(&e, s8, f)) != 0) {
            nt_tx_frame(&tx, f, c_send, 0);
            frames++;
        }
        if (i % 960 == 959) {           /* 20 ms */
            now += 20;
            nt_core_mic(&c, now);
            CHECK_EQ(nt_core_tick(&c, now, 1, &x), NTA_NONE);
            radio_pump();
            server_pump();
        }
    }
    CHECK_EQ(nt_core_ptt(&c, 0, now, 1, &x), NTA_STOP);
    while ((n = nt_enc_flush(&e, f)) != 0) {
        nt_tx_frame(&tx, f, c_send, 0);
        frames++;
    }
    nt_tx_end(&tx, c_send, 0);
    we_talk = 0;
    server_pump();
    radio_pump();
    lv = srv.frames ? sqrt(srv.sq / (srv.frames * (double)AMBE_N)) : 0;
    CHECK_EQ(frames, 50);
    CHECK(srv.frames >= 50);            /* every frame (DMR, YSF: padded to their bursts) */
    CHECK(srv.frames <= 54);
    CHECK_EQ(srv.hdr, 1);
    CHECK_EQ(srv.end, net == HSN_DMR || net == HSN_YSF || net == HSN_M17 || net == HSN_DEXTRA ? 1 : 0);
    CHECK_EQ(srv.bad_ids, 0);
    CHECK(net == HSN_DMR || !strncmp(srv.src, "W1BAW", 5));
    CHECK(lv > voice_rms() * 0.2);
    CHECK(lv < voice_rms() * 4);
    printf("%-6s mic -> network: %d frames encoded, %d packets, %d frames heard by the fake server, level %.0f of %.0f\n",
           name, frames, c_sent, srv.frames, lv, voice_rms());
}

/* the fake server talks 1 s as N0CALL: the radio's receive path to the speaker */
static void talk_down(int net, const char *name, int muted)
{
    static struct nt_tx tx;
    struct nt_tx_ctx t;
    struct nt_enc e;
    uint8_t f[9];
    int n, before = spk_frames;
    double sq0 = spk_sq, lv;

    memset(&t, 0, sizeof t);
    t.net = (uint8_t)net;
    format(t.call, sizeof t.call, "%s", "N0CALL");
    format(t.ref, sizeof t.ref, "%s", "XRF012");
    t.mod = 'C';
    t.src = MY_ID + 1;
    t.dst = TG;
    t.rptr = srv.id;
    t.slot = 2;
    t.cc = 1;
    ambe_dec_init(&spk_ad);
    c2dec_init(&spk_cd);
    memset(posts, 0, sizeof posts);
    posted_call = not_net = 0;
    we_talk = muted;
    nt_enc_start(&e, nt_codec_of_net(net), &ae, &ce);
    nt_tx_begin(&tx, &t, 0x7777);
    for (int i = 0; i < 8000; i++)
        if ((n = nt_enc_put(&e, (int16_t)voice(i / 8000.0), f)) != 0) {
            nt_tx_frame(&tx, f, s_send, 0);
            for (int k = 0; k < 4; k++, now += 5)
                radio_pump();
        }
    while (nt_enc_flush(&e, f))
        nt_tx_frame(&tx, f, s_send, 0);
    nt_tx_end(&tx, s_send, 0);
    for (int k = 0; k < 600; k++, now += 5)     /* 3 s: played out, ended */
        radio_pump();
    we_talk = 0;
    n = spk_frames - before;
    lv = n ? sqrt((spk_sq - sq0) / (n * (double)AMBE_N)) : 0;
    if (muted) {
        CHECK_EQ(n, 0);                 /* half duplex: nothing played while we talk */
        return;
    }
    CHECK(n >= 48);
    CHECK(lv > voice_rms() * 0.2);
    CHECK(lv < voice_rms() * 4);
    if (net != HSN_DEXTRA) {
        struct hs_heard_list hl;

        CHECK(posts[CI_ALIVE] > 0);
        CHECK(posts[CI_END] > 0);
        CHECK_EQ(not_net, 0);
        hs_net_heard(&hl);
        CHECK(hl.n >= 1);
        if (net == HSN_DMR) {
            CHECK(posts[CI_IDS] > 0);
            CHECK_EQ(hl.h[0].id, MY_ID + 1);
            CHECK_EQ(hl.h[0].dst, TG);
        } else {
            CHECK_EQ(posted_call, 1);
            CHECK_STR(hl.h[0].call, "N0CALL");
        }
        CHECK_EQ(hl.h[0].side, HS_SIDE_NET);
    } else {
        CHECK_STR(ds.call.my, "N0CALL");
    }
    printf("%-6s network -> speaker: %d frames played, level %.0f of %.0f\n", name, n, lv, voice_rms());
}

static void password(void)
{
    struct settings s;
    const char *why;

    /* the card's password in place of a wrong typed one: logged in */
    format(card_pw, sizeof card_pw, "%s", PASS);
    host_text_clear();
    CHECK(link_up(HSN_DMR));
    CHECK_EQ(srv.naks, 0);
    CHECK_EQ(srv.logins, 1);
    CHECK_EQ(srv.leaks, 0);             /* only its SHA-256 answer went out */
    CHECK_STR(secret, PASS);            /* registered: log.c stars it */
    CHECK(!host_text_has(PASS));        /* and never handed to the log */
    /* no card password, a wrong typed one: the master refuses */
    card_pw[0] = 0;
    memset(&srv, 0, sizeof srv);
    srv.net = HSN_DMR;
    settings_for(&s, "wrong-pass");
    hs_net_init();
    hs_net_configure(HSN_DMR, &s, "W1BAW", 1, &why);
    for (int i = 0; i < 400 && !linked(); i++, now += 10) {
        radio_pump();
        server_pump();
    }
    CHECK(!linked());
    CHECK(srv.naks >= 1);
    CHECK(!host_text_has("wrong-pass"));
    format(card_pw, sizeof card_pw, "%s", PASS);
}

/* Fix 2026-12-23: the hotspot's "keep-alives sent" was DExtra's count for
 * every network (on the radio: 58 kept on M17 while it went on sending).
 * hs_net_polls() counts the running network's own: DMR's pings and YSF's
 * polls go out on their own clock, M17 answers the reflector's PING. */
static void keepalives(int net, const char *name)
{
    uint32_t p0 = hs_net_polls();
    uint8_t call6[6];

    if (net == HSN_M17) {
        m17n_call6("W1BAW", call6);
        for (int k = 0; k < 3; k++) {
            reply("PING", call6, 6);
            for (int i = 0; i < 20; i++, now += 10) {
                radio_pump();
                server_pump();
            }
        }
    } else {
        for (int i = 0; i < 3500; i++, now += 10) {     /* 35 s: three 10 s rounds */
            radio_pump();
            server_pump();
        }
    }
    printf("%s: keep-alives %lu -> %lu\n", name, (unsigned long)p0, (unsigned long)hs_net_polls());
    CHECK(linked());
    CHECK(hs_net_polls() >= p0 + 3);
}

/* Fix 2026-12-23: a NET or host change unlinks the old reflector first.
 * Linked on @net: the same network and reflector gives nothing and keeps
 * the link; the same network on a moved host gives its unlink and links
 * again when wanted; another network gives the unlink, then it links. */
static void switching(int net, const char *name)
{
    uint8_t out[512];
    int n, to = net == HSN_M17 ? HSN_YSF : HSN_M17;

    CHECK(linked());
    CHECK_EQ(hs_net_leave(net, 0, out), 0);
    CHECK(linked());
    n = hs_net_leave(net, 1, out);      /* another host, the same network */
    CHECK(n > 0);
    CHECK(!linked());
    CHECK(link_up(net));
    n = hs_net_leave(to, 0, out);
    printf("%s: switching away gives %d bytes\n", name, n);
    CHECK(n > 0);
    if (net == HSN_YSF)
        CHECK(n >= 4 && !memcmp(out, "YSFU", 4));
    else if (net == HSN_M17)
        CHECK(n >= 4 && !memcmp(out, "DISC", 4));
    else if (net == HSN_DMR)
        CHECK(n >= 5 && !memcmp(out, "RPTCL", 5));
    CHECK(!linked());
    CHECK(link_up(to));
}

int main(void)
{
    static const struct { int net; const char *name; } nets[] = {
        { HSN_DEXTRA, "DExtra" }, { HSN_DMR, "DMR" }, { HSN_YSF, "YSF" }, { HSN_M17, "M17" },
    };

    if (!sockets()) {
        CHECK(!"UDP sockets on 127.0.0.1");
        return check_done("test_nt_net");
    }
    password();
    for (int i = 0; i < 4; i++) {
        CHECK(link_up(nets[i].net));
        talk_up(nets[i].net, nets[i].name);
        talk_down(nets[i].net, nets[i].name, 0);
        talk_down(nets[i].net, nets[i].name, 1);
        if (nets[i].net != HSN_DEXTRA) {
            keepalives(nets[i].net, nets[i].name);
            switching(nets[i].net, nets[i].name);
        }
    }
    close(ss);
    close(cs);
    return check_done("test_nt_net");
}
