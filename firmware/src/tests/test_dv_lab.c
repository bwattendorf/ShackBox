/* The hotspot / DV GW chain end to end, on the PC, against a SEPARATE
 * process (tools/dv_lab.py) over a real UDP socket behind udp_peer.h
 * (tests/host/udp_peer_host.c). Only the hardware is faked: the socket is a
 * real POSIX UDP socket to 127.0.0.1, and the firmware's own link, framing,
 * receive, jitter buffer, relay, transcode and NET VOICE routing code is
 * built and run.
 *
 * For each network (DExtra, DMR Homebrew, YSF, M17, P25, NXDN) it links to
 * the lab, hears a call the lab plays (sound for every one but NXDN, whose
 * reflector packets' voice is not published: a caller id, and the sound
 * only with a made-up layout, to try the rest of the way), rides
 * out packet loss / duplication / reordering / delay, relays an RF call to
 * the lab (RF -> network), and routes a NET VOICE saved room to the right
 * server. The transcoder (hs_xcode.c) is measured on every codec pair in
 * tests/test_hs_xcode.c; here the relay is driven so a transcoded RF call
 * reaches the lab.
 *
 * The frames the lab plays are built by the firmware's OWN framers and
 * encoders (nt_tx.c, nt_enc.c, the vocoders), standing in for a far-end
 * station, then handed to the lab to relay back. So this proves the chain
 * against a correct peer built from the same documents (docs/PROVENANCE.md,
 * docs/HS_NETWORKS.md), NOT that a public reflector accepts ShackBox.
 *
 * Call signs and ids are placeholders: our station N0CALL, the far end
 * K1ABC / id 1234568, our DMR id 1234567, tg 91, password "passw0rd-test".
 */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <signal.h>
#include "host.h"
#include "rtos.h"
#include "udp_peer.h"
#include "ambe.h"
#include "imbe.h"
#include "c2enc.h"
#include "c2dec.h"
#include "../app/hs_net.c"
#include "../app/nt_core.h"
#include "../app/nt_enc.h"
#include "../app/nt_tx.h"
#include "../app/dextra.h"
#include "../app/dvstream.h"
#include "../app/sha256.h"
#include "../app/hs_core.h"
#include "../app/hs_relay.h"
#include "../app/hs_refl.h"
#include "../app/net_voice.h"

#define PASS "passw0rd-test"
#define OUR_ID 1234567u
#define FAR_ID 1234568u
#define TG 91u

static uint32_t now = 1000;
static int cur_net;                     /* HSN_* */
static struct dxl lk;                   /* DExtra, as hotspot.c runs it */
static struct dvstream ds;
static ambe_encoder ae;
static struct c2enc ce;

/* ------------------------------------------------------ small helpers */
static void memz(void *p, unsigned n)
{
    unsigned char *b = p;

    while (n--)
        *b++ = 0;
}

/* tiny string helpers (no <string.h>: it clashes with -Dmemcmp=lib_memcmp) */
static char *strchr_c(char *s, int c)
{
    for (; *s; s++)
        if (*s == c)
            return s;
    return 0;
}
static int strncmp_c(const char *s, const char *key)
{
    while (*key)
        if (*s++ != *key++)
            return 0;
    return 1;
}
static long atol_after(const char *s, const char *key)
{
    long v = 0;

    while (*key)
        key++, s++;
    if (*s == '=')
        s++;
    while (*s >= '0' && *s <= '9')
        v = v * 10 + (*s++ - '0');
    return v;
}

/* ------------------------------------------------------ firmware surroundings */
struct gps_state gps;
static int we_talk;
int nt_talking(void) { return we_talk; }
static char card_pw[24];
const char *hs_card_dmr_own(const char *host) { (void)host; return 0; }
const char *hs_card_dmr_plain(void) { return card_pw; }
void log_secret(int slot, const char *t) { (void)slot; (void)t; }

static ambe_decoder spk_ad;
static imbe_decoder spk_id;
static c2dec_t spk_cd;
/* the sound itself, to hold against the direct decode of the frames played */
#define PCM_FRAMES 96
static int16_t spk_pcm[PCM_FRAMES][160], direct_pcm[PCM_FRAMES][160];
static double spk_sq;
static int spk_frames;
static void speaker(int codec, const uint8_t *b, int n)
{
    int16_t pcm[AMBE_N];

    if (codec == 1)
        ambe_dec_frame(&spk_ad, b, pcm);
    else if (codec == 2)
        ambe_dec_frame_dstar(&spk_ad, b, pcm);
    else if (codec == 3 && n == 18)
        imbe_dec_frame(&spk_id, b, pcm);
    else if (codec == 4 && n == 9 && b[8])
        c2dec_decode(&spk_cd, b, pcm);
    else
        return;
    for (int i = 0; i < AMBE_N; i++) {
        spk_sq += (double)pcm[i] * pcm[i];
        if (spk_frames < PCM_FRAMES)
            spk_pcm[spk_frames][i] = pcm[i];
    }
    spk_frames++;
}
void (*call_rx_frame)(int codec, const uint8_t *b, int n) = speaker;
int call_rx_post(int type, const uint8_t *p, int n) { (void)type; (void)p; (void)n; return 1; }
int call_rx_active(void) { return 0; }

/* ------------------------------------------------------ a far-end call (nt_tx) */
#define CAP_MAX 96
static uint8_t cap_buf[CAP_MAX][160];
static int cap_len[CAP_MAX], cap_count;
static void cap_reset(void) { cap_count = 0; }
static void cap_sink(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (cap_count < CAP_MAX && n <= 160) {
        for (int i = 0; i < n; i++)
            cap_buf[cap_count][i] = p[i];
        cap_len[cap_count++] = n;
    }
}

static double voice(double t)
{
    double s = 0;

    for (int k = 1; k * 140 < 3600; k++) {
        double f = k * 140, a = 1.0 / (1 + pow((f - 600) / 200, 2)) + 0.5 / (1 + pow((f - 1700) / 300, 2));

        s += a * sin(2 * M_PI * f * t + k);
    }
    return 4000 * s;
}

static char playbuf[131072];

/* turn the captured datagrams into a ';'-joined hex list */
static int cap_to_hex(void)
{
    int pos = 0;

    for (int d = 0; d < cap_count; d++) {
        for (int b = 0; b < cap_len[d]; b++)
            pos += format(playbuf + pos, (int)sizeof playbuf - pos, "%02x", cap_buf[d][b]);
        if (d + 1 < cap_count)
            playbuf[pos++] = ';';
    }
    playbuf[pos] = 0;
    return cap_count;
}

/* a far-end voice call's datagrams (DExtra / DMR / YSF / M17) into playbuf */
static int build_voice_call(int net)
{
    struct nt_tx tx;
    struct nt_tx_ctx x;
    struct nt_enc e;
    uint8_t f[9];

    memz(&x, sizeof x);
    x.net = (uint8_t)net;
    format(x.call, sizeof x.call, "%s", "K1ABC");
    format(x.ref, sizeof x.ref, "%s", "XRF012");
    x.mod = 'C';
    x.src = FAR_ID;
    x.dst = TG;
    x.rptr = FAR_ID;
    x.slot = 2;
    x.cc = 1;
    cap_reset();
    nt_enc_start(&e, nt_codec_of_net(net), &ae, &ce);
    nt_tx_begin(&tx, &x, 0x7777);
    for (int i = 0; i < 160 * 20; i++)         /* ~0.4 s of voice */
        if (nt_enc_put(&e, (int16_t)voice(i / 8000.0), f))
            nt_tx_frame(&tx, f, cap_sink, 0);
    while (nt_enc_flush(&e, f))
        nt_tx_frame(&tx, f, cap_sink, 0);
    nt_tx_end(&tx, cap_sink, 0);
    return cap_to_hex();
}

/* P25: @frames of voice from @first on, IMBE by the radio's own encoder, in the
 * reflector's records; the direct decode of the same frames in direct_pcm */
static int build_p25_voice(int first, int frames)
{
    imbe_encoder *e = malloc(sizeof *e);
    imbe_decoder d;
    int k = 0;

    imbe_enc_init(e);
    imbe_dec_init(&d);
    cap_reset();
    cap_len[0] = sbx_p25_build(-1, 0, 0, 0, cap_buf[0], 160);
    cap_count = 1;
    for (long i = 0; k < frames; i++) {
        int16_t in[160];
        uint8_t f18[18], v[HS_IMBE_BITS];

        for (int s = 0; s < 160; s++)
            in[s] = (int16_t)voice((i * 160 + s) / 8000.0);
        if (!imbe_enc_frame18(e, in, f18))
            continue;
        CHECK_EQ(hs_imbe_pack(f18, v), 0);
        imbe_dec_frame(&d, f18, direct_pcm[k]);
        cap_len[cap_count] = sbx_p25_build((first + k) % 18, v, FAR_ID, TG, cap_buf[cap_count], 160);
        cap_count++;
        k++;
    }
    cap_len[cap_count] = sbx_p25_build(18, 0, 0, 0, cap_buf[cap_count], 160);
    cap_count++;
    free(e);
    return cap_to_hex();
}

/* NXDN with a MADE-UP layout: where a real reflector has the voice is not
 * published (crates/hsnet/src/nxdn.rs); this only tries the way after it */
static const struct sbx_nxdn_layout nx_made_up = {
    .frames = 4, .bits = 49, .flag_at = 10, .flag_mask = 0xFF, .flag_value = 0x3C, .first_bit = { 91, 155, 219, 283 }
};
static int build_nxdn_voice(int packets)
{
    ambe_decoder d;
    struct nt_enc e;
    uint8_t f[9], d49[49];
    long i = 0;

    ambe_dec_init(&d);
    nt_enc_start(&e, HSC_AMBE2, &ae, &ce);
    cap_reset();
    for (int p = 0; p < packets; p++) {
        uint8_t *b = cap_buf[cap_count];

        for (int k = 0; k < 43; k++)
            b[k] = 0;
        b[0] = 'N'; b[1] = 'X'; b[2] = 'D'; b[3] = 'N'; b[4] = 'D';
        b[5] = (FAR_ID >> 8) & 0xff; b[6] = FAR_ID & 0xff;
        b[8] = TG & 0xff;
        b[9] = p == packets - 1 ? (0x01 | 0x08) : 0x01;
        b[10] = nx_made_up.flag_value;
        for (int k = 0; k < 4; k++) {
            while (!nt_enc_put(&e, (int16_t)voice(i / 8000.0), f))
                i++;
            i++;
            ambe_decode_frame(f, d49);
            ambe_encode_frame(d49, f);
            ambe_dec_frame(&d, f, direct_pcm[p * 4 + k]);
            for (int n = 0; n < 49; n++) {
                int at = nx_made_up.first_bit[k] + n;

                b[at / 8] |= (uint8_t)(d49[n] << (7 - at % 8));
            }
        }
        cap_len[cap_count++] = 43;
    }
    return cap_to_hex();
}

/* P25 / NXDN frames whose voice can not be read: a short id-bearing stream */
static int build_p25_call(void)
{
    cap_count = 0;
    for (int i = 0; i < 8; i++) {             /* LDU1 records carry the src id */
        cap_buf[cap_count][0] = 0x66;         /* P25_LDU1 */
        cap_buf[cap_count][1] = (FAR_ID >> 16) & 0xff;
        cap_buf[cap_count][2] = (FAR_ID >> 8) & 0xff;
        cap_buf[cap_count][3] = FAR_ID & 0xff;
        for (int b = 4; b < 18; b++)
            cap_buf[cap_count][b] = 0;
        cap_len[cap_count++] = 18;
    }
    cap_buf[cap_count][0] = 0x80;             /* P25_STREAM_END */
    cap_len[cap_count++] = 1;
    return cap_to_hex();
}

static int build_nxdn_call(void)
{
    cap_count = 0;
    for (int i = 0; i < 8; i++) {
        uint8_t *b = cap_buf[cap_count];

        b[0] = 'N'; b[1] = 'X'; b[2] = 'D'; b[3] = 'N'; b[4] = 'D';
        b[5] = (FAR_ID >> 8) & 0xff; b[6] = FAR_ID & 0xff;    /* source */
        b[7] = (TG >> 8) & 0xff; b[8] = TG & 0xff;            /* dest = tg */
        b[9] = i == 7 ? (0x01 | 0x08) : 0x01;                /* group, end on last */
        for (int k = 10; k < 43; k++)
            b[k] = 0;
        cap_len[cap_count++] = 43;
    }
    return cap_to_hex();
}

/* ------------------------------------------------------ the lab (a subprocess) */
static pid_t lab_pid = -1;
static int ctrl_fd = -1;

static void lab_stop(void)
{
    if (ctrl_fd >= 0) {
        if (write(ctrl_fd, "QUIT\n", 5) < 0)
            ;                           /* best effort */
        close(ctrl_fd);
        ctrl_fd = -1;
    }
    if (lab_pid > 0) {
        for (int i = 0; i < 50; i++) {
            if (waitpid(lab_pid, 0, WNOHANG) == lab_pid) {
                lab_pid = -1;
                return;
            }
            usleep(20000);
        }
        kill(lab_pid, SIGTERM);
        waitpid(lab_pid, 0, 0);
        lab_pid = -1;
    }
}

/* the lab's ports, HSN_* each: free ones, ours alone. The networks' own
 * numbers would do for one run; two at a time (another folder's make
 * test) would each get the other's packets, as the lab may share a port */
static uint16_t ports[HSN_NXDN + 1];
static int ports_pick(void)
{
    int fd[HSN_NXDN + 1], ok = 1;

    for (int i = 1; i <= HSN_NXDN; i++) {       /* all held at once: no number twice */
        struct sockaddr_in a;
        socklen_t n = sizeof a;

        memz(&a, sizeof a);
        a.sin_family = AF_INET;
        a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
        fd[i] = socket(AF_INET, SOCK_DGRAM, 0);
        ok &= fd[i] >= 0 && !bind(fd[i], (struct sockaddr *)&a, sizeof a) &&
              !getsockname(fd[i], (struct sockaddr *)&a, &n);
        ports[i] = ntohs(a.sin_port);
    }
    for (int i = 1; i <= HSN_NXDN; i++)
        close(fd[i]);
    return ok;
}

static int lab_start(void)
{
    static const char *const word[] = { [HSN_DMR] = "dmr", [HSN_YSF] = "ysf", [HSN_M17] = "m17",
                                        [HSN_DEXTRA] = "dextra", [HSN_P25] = "p25", [HSN_NXDN] = "nxdn" };
    static char opt[HSN_NXDN + 1][32];
    int pr[2];

    if (!ports_pick())
        return 0;
    for (int i = 1; i <= HSN_NXDN; i++)
        format(opt[i], sizeof opt[i], "--port=%s=%d", word[i], ports[i]);

    if (pipe(pr))
        return 0;
    lab_pid = fork();
    if (lab_pid < 0)
        return 0;
    if (lab_pid == 0) {
        dup2(pr[1], 1);
        close(pr[0]);
        close(pr[1]);
        const char *py = getenv("PYTHON");
#ifndef DV_LAB_PY
#define DV_LAB_PY "../tools/dv_lab.py"
#endif
        const char *path = getenv("DV_LAB_PY");

        execlp(py ? py : "python3", py ? py : "python3", "-I",
               path ? path : DV_LAB_PY, "--control", "0", "--quiet",
               "--m17-ping", "0.3", "--seed", "1", "--exit-with-parent",
               opt[1], opt[2], opt[3], opt[4], opt[5], opt[6], (char *)0);
        _exit(127);
    }
    close(pr[1]);
    char line[64];
    int n = 0;
    char c;

    while (n < (int)sizeof line - 1 && read(pr[0], &c, 1) == 1 && c != '\n')
        line[n++] = c;
    line[n] = 0;
    close(pr[0]);
    int port = 0;

    if (sscanf(line, "control %d", &port) != 1 || port <= 0)
        return 0;
    ctrl_fd = socket(AF_INET, SOCK_STREAM, 0);
    struct sockaddr_in a;

    memz(&a, sizeof a);
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    a.sin_port = htons((uint16_t)port);
    for (int i = 0; i < 100; i++) {
        if (!connect(ctrl_fd, (struct sockaddr *)&a, sizeof a))
            return 1;
        usleep(20000);
    }
    return 0;
}

static int lab_cmd(const char *cmd, char *out, int cap)
{
    unsigned len = 0;

    while (cmd[len])
        len++;
    if (write(ctrl_fd, cmd, len) != (ssize_t)len || write(ctrl_fd, "\n", 1) != 1)
        return 0;
    int n = 0;
    char c;

    while (n < cap - 1 && read(ctrl_fd, &c, 1) == 1 && c != '\n')
        out[n++] = c;
    out[n] = 0;
    return 1;
}

/* PLAY playbuf's frames (set by a build_*_call) to the linked client */
static int lab_play(const char *net)
{
    static char cmd[140000];
    char out[64];

    /* a datagram each 20 ms, or NXDN's with four frames in it each 80 */
    format(cmd, sizeof cmd, "PLAY %s %s %d", net, playbuf, cur_net == HSN_NXDN ? 80 : 20);
    return lab_cmd(cmd, out, sizeof out) && out[0] == 'O';
}

static int lab_reply_ok(const char *cmd)
{
    char out[256];

    return lab_cmd(cmd, out, sizeof out) && out[0] == 'O' && out[1] == 'K';
}

static int lab_linked(const char *net)
{
    char cmd[32], out[64];

    format(cmd, sizeof cmd, "LINKED %s", net);
    return lab_cmd(cmd, out, sizeof out) && out[0] == '1';
}

static long lab_stat_int(const char *net, const char *key)
{
    char cmd[32], out[256];

    format(cmd, sizeof cmd, "STAT %s", net);
    if (!lab_cmd(cmd, out, sizeof out))
        return -1;
    char *q = out;
    unsigned klen = 0;

    while (key[klen])
        klen++;
    /* match KEY only where it is a whole word followed by '=' (so "in"
     * does not match the "in" inside "linked") */
    while ((q = strchr_c(q, key[0])) != 0) {
        if (strncmp_c(q, key) && q[klen] == '=' && (q == out || q[-1] == ' '))
            return atol_after(q, key);
        q++;
    }
    return -1;
}

/* ------------------------------------------------------ the firmware transport */
static void rx_dispatch(const uint8_t *p, int n)
{
    if (cur_net == HSN_DEXTRA) {
        struct dsvt v;
        enum dextra_kind kind = dextra_parse(p, n, lk.call8, lk.mod, &v);

        dxl_heard(&lk, now, kind);
        if (kind == DX_HEADER)
            dvs_header(&ds, now, v.id, v.hdr);
        else if (kind == DX_VOICE)
            dvs_voice(&ds, now, v.id, v.seq, v.last, v.ambe, v.slow);
    } else {
        hs_net_datagram(p, n, now);
    }
}

static void step_tx(void)
{
    uint8_t out[300];
    int k;
    struct udp_peer_info u;

    udp_peer_info(&u);
    int open = u.state == UDPP_OPEN;

    if (cur_net == HSN_DEXTRA) {
        while ((k = dxl_step(&lk, now, open, out)) > 0)
            udp_peer_send(out, k);
    } else {
        while ((k = hs_net_step(now, open, out)) > 0)
            udp_peer_send(out, k);
    }
}

static void play_rx(void)
{
    uint8_t f[9];
    enum dvs_out r;

    if (cur_net == HSN_DEXTRA) {
        while ((r = dvs_tick(&ds, now, f)) != DVS_NOTHING)
            if (r != DVS_MUTE && !we_talk)
                speaker(2, f, 9);
    } else {
        hs_net_play(now);
    }
}

static void pump(void)
{
    udp_peer_poll(1);
    step_tx();
    play_rx();
    now += 5;
    host_rtos_ticks = now;
    usleep(5000);                       /* track wall clock so the jitter buffer's timing holds */
}

static void pump_for(int ms)
{
    for (int i = 0; i < ms / 5; i++)
        pump();
}

static int fw_linked(void)
{
    const char *why;
    uint32_t at;

    return cur_net == HSN_DEXTRA ? lk.state == DXL_LINKED : hs_net_link(&why, &at) == 2;
}

/* ------------------------------------------------------ link a network to the lab */
static const char *net_key(int net)
{
    switch (net) {
    case HSN_DEXTRA: return "dextra";
    case HSN_DMR: return "dmr";
    case HSN_YSF: return "ysf";
    case HSN_M17: return "m17";
    case HSN_P25: return "p25";
    case HSN_NXDN: return "nxdn";
    }
    return "?";
}
static uint16_t net_port(int net)
{
    return net > HSN_OFF && net <= HSN_NXDN ? ports[net] : 0;
}

static void rx_cb(const uint8_t *p, int n) { rx_dispatch(p, n); }

static int link_net(int net)
{
    struct settings s;
    const char *why;

    cur_net = net;
    memz(&s, sizeof s);
    s.dmr_id = OUR_ID;
    s.hsx_essid = 1;
    s.hsx_slot = 2;
    s.hsx_cc = 1;
    s.hsx_tg = TG;
    s.hsx_mod = 'C';
    format(s.hsx_pass, sizeof s.hsx_pass, "%s", PASS);
    if (net == HSN_DEXTRA) {
        char call8[DEXTRA_CALL_LEN + 1];

        dextra_call8("N0CALL", call8);
        dxl_init(&lk);
        dvs_init(&ds);
        dxl_want(&lk, 1, call8, 'C');
    } else {
        hs_net_configure(net, &s, "N0CALL", 1, &why);
    }
    udp_peer_open("127.0.0.1", 0, net_port(net), net_port(net), rx_cb);
    for (int i = 0; i < 400 && !fw_linked(); i++)
        pump();
    return fw_linked();
}

static void unlink_net(void)
{
    struct settings s;
    const char *why;

    if (cur_net == HSN_DEXTRA) {
        dxl_want(&lk, 0, lk.call8, lk.mod);
    } else {
        memz(&s, sizeof s);
        s.dmr_id = OUR_ID;
        s.hsx_tg = TG;
        hs_net_configure(cur_net, &s, "N0CALL", 0, &why);
    }
    pump_for(300);
    udp_peer_close();
}

/* ------------------------------------------------------ per-network tests */
static void t_link_and_hear(int net)
{
    const char *k = net_key(net);
    int sound = net != HSN_P25 && net != HSN_NXDN;      /* (their sound: t_refl_sound) */
    char lab[40], out[64];

    format(lab, sizeof lab, "RESET %s", k);
    lab_reply_ok(lab);
    ambe_dec_init(&spk_ad);
    c2dec_init(&spk_cd);

    CHECK(link_net(net));
    CHECK(lab_linked(k));
    printf("%-6s linked (fw %d, lab %d)\n", k, fw_linked(), lab_linked(k));

    int before = spk_frames;
    long heard_before = lab_stat_int(k, "in");    /* unused for play */

    (void)heard_before;
    if (sound)
        build_voice_call(net);
    else if (net == HSN_P25)
        build_p25_call();
    else
        build_nxdn_call();
    CHECK(lab_play(k));
    pump_for(sound || net == HSN_NXDN ? 1200 : 600);

    if (sound) {
        int n = spk_frames - before;

        CHECK(n >= 6);                             /* the call was decoded (tolerant) */
        printf("%-6s network -> speaker: %d frames decoded\n", k, n);
    } else {
        struct hs_heard_list hl;

        /* NXDN source ids are 16-bit on the wire; P25's are 24-bit */
        uint32_t want = net == HSN_NXDN ? (FAR_ID & 0xffffu) : FAR_ID;

        hs_net_heard(&hl);
        CHECK(hl.n >= 1);
        if (hl.n >= 1) {
            CHECK_EQ(hl.h[0].id, want);
            printf("%-6s network -> who is talking: id %lu\n", k, (unsigned long)hl.h[0].id);
        }
    }
    (void)out;
}

/* a P25 or NXDN reflector's call as sound: every frame, in order, and the
 * same samples as the direct decode of what was put in */
static void t_refl_sound(int net)
{
    const char *k = net_key(net);
    struct hs_heard_list hl;
    int frames = 40, same = 1;
    double sq = 0;

    pump_for(2500);                     /* the call before it over */
    if (net == HSN_P25)
        build_p25_voice(0, frames);
    else
        build_nxdn_voice(frames / 4);
    ambe_dec_init(&spk_ad);
    imbe_dec_init(&spk_id);
    spk_frames = 0;
    CHECK(lab_play(k));
    pump_for(2500);
    CHECK_EQ(spk_frames, frames);
    for (int f = 0; f < frames && f < spk_frames; f++)
        for (int i = 0; i < 160; i++) {
            same &= spk_pcm[f][i] == direct_pcm[f][i];
            sq += (double)spk_pcm[f][i] * spk_pcm[f][i];
        }
    CHECK(same);
    sq = sqrt(sq / (frames * 160));
    CHECK(sq > 300);                    /* a voice, not silence */
    hs_net_heard(&hl);
    CHECK(hl.n >= 1);
    CHECK_EQ(hl.h[0].id, net == HSN_NXDN ? (FAR_ID & 0xffffu) : FAR_ID);
    CHECK_EQ(hl.h[0].dst, TG);
    CHECK_EQ(hl.h[0].active, 0);
    printf("%-6s network -> speaker: %d frames, the same samples as the direct decode (rms %.0f)\n", k, spk_frames, sq);
}

static void t_impair(int net)
{
    const char *k = net_key(net);
    char cmd[64];

    /* loss, dup, reorder and a little delay, all at once, on a voice call */
    format(cmd, sizeof cmd, "IMPAIR %s drop=0.2 dup=0.1 reorder=0.2 delay=10", k);
    CHECK(lab_reply_ok(cmd));
    ambe_dec_init(&spk_ad);
    c2dec_init(&spk_cd);
    int before = spk_frames;

    if (net == HSN_P25)
        build_p25_voice(5, 90);         /* (it is heard once it has said it is clear: five times in this) */
    else
        build_voice_call(net);
    CHECK(lab_play(k));
    pump_for(net == HSN_P25 ? 2500 : 1500);
    int n = spk_frames - before;

    CHECK(fw_linked());                            /* the link rode it out */
    CHECK(n >= 3);                                 /* frames still got through */
    printf("%-6s with 20%% loss/reorder, 10%% dup, 10 ms delay: %d frames, still linked\n", k, n);
    format(cmd, sizeof cmd, "CLEARIMPAIR %s", k);
    lab_reply_ok(cmd);
}

/* RF -> network: an RF call through the real relay (hs_relay.c) reaches the
 * lab. Same-codec reframing (DMR/YSF/M17/DExtra); P25/NXDN have no network
 * send (receive-only), so they are not relayed. */
static struct hs_relay relay;
static struct hs_floor rfl;
static struct hs_rf_ring ring;
static int relay_sent;
static void relay_send(void *arg, const uint8_t *p, int n) { (void)arg; relay_sent += udp_peer_send(p, n); }

/* a P25 handheld's call -> the P25 reflector: closed as it ships; opened
 * (hs_net_proven, the console's bench switch), the lab, whose own table of
 * the records is not the firmware's, reads every voice frame of it */
static void t_relay_p25(void)
{
    static uint8_t f18[40][18];
    struct hs_cfg c = { .on = 1, .net = HSN_P25, .rf_modes = HSM_BIT(HSM_P25), .relay = 1 };
    struct nt_tx_ctx me = { .net = HSN_P25, .call = "N0CALL", .src = OUR_ID, .dst = TG };
    imbe_encoder *e = malloc(sizeof *e);
    struct sha256 h;
    uint8_t dig[32];
    char want[24], out[256];
    int k = 0;

    imbe_enc_init(e);
    sha256_init(&h);
    for (long i = 0; k < 40; i++) {
        int16_t in[160];
        uint8_t v[HS_IMBE_BITS];

        for (int s = 0; s < 160; s++)
            in[s] = (int16_t)voice((i * 160 + s) / 8000.0);
        if (!imbe_enc_frame18(e, in, f18[k]))
            continue;
        hs_imbe_pack(f18[k++], v);
        sha256_add(&h, v, sizeof v);
    }
    sha256_end(&h, dig);
    free(e);
    for (int open = 0; open < 2; open++) {
        struct hs_rf_ev ev;

        hs_net_proven(HSN_P25, HS_TO_NET, open);
        lab_reply_ok("RESET p25");
        hs_relay_init(&relay);
        hs_floor_init(&rfl, 3000);
        hs_rf_put(&ring, HSE_BEGIN, CALL_P25, 0, 0, 0, 0);
        hs_rf_put(&ring, HSE_IDS, CALL_GROUP, OUR_ID, TG, 0, 0);
        for (int i = 0; i < 40; i++)
            hs_rf_put(&ring, HSE_FRAME, HSC_IMBE, 0, 0, f18[i], 18);
        hs_rf_put(&ring, HSE_END, 0, 0, 0, 0, 0);
        while (hs_rf_get(&ring, &ev)) {
            hs_relay_event(&relay, &ev, &c, 1, &rfl, now, &me, 0x4321, relay_send, 0);
            pump();
        }
        pump_for(100);
        CHECK_EQ(lab_stat_int("p25", "voice"), open ? 40 : 0);
        CHECK_EQ(lab_stat_int("p25", "badrec"), 0);
        CHECK_EQ(lab_stat_int("p25", "gaps"), 0);
        CHECK_EQ(lab_stat_int("p25", "ends"), open);
        CHECK_EQ(relay.why, open ? HSW_OK : HSW_NOT_PROVEN);
    }
    hs_net_proven(HSN_P25, HS_TO_NET, 0);
    CHECK_EQ(lab_stat_int("p25", "last_src"), OUR_ID);
    format(want, sizeof want, "imbe=%02x%02x%02x%02x", dig[0], dig[1], dig[2], dig[3]);
    CHECK(lab_cmd("STAT p25", out, sizeof out));
    {
        const char *q = out;

        while (*q && !strncmp_c(q, want))
            q++;
        CHECK(*q != 0);                 /* the same voice bytes, in order */
    }
    printf("p25    RF -> network: closed as it ships; opened, 40 voice frames read by the lab\n");
}

static int call_mode_of(int net)
{
    switch (net) {
    case HSN_DMR: return CALL_DMR;
    case HSN_YSF: return CALL_YSF;
    case HSN_M17: return CALL_M17;
    case HSN_DEXTRA: return CALL_DSTAR;
    }
    return 0;
}
static int hsm_of(int net)
{
    switch (net) {
    case HSN_DMR: return HSM_DMR;
    case HSN_YSF: return HSM_YSF;
    case HSN_M17: return HSM_M17;
    case HSN_DEXTRA: return HSM_DSTAR;
    }
    return 0;
}

static void t_relay(int net)
{
    const char *k = net_key(net);
    struct hs_cfg c;
    struct nt_tx_ctx me;
    struct nt_enc e;
    uint8_t frames[16][9];
    int nf = 0;
    uint8_t f[9];
    char cmd[40];

    format(cmd, sizeof cmd, "RESET %s", k);
    lab_reply_ok(cmd);
    /* make a few voice frames in the network's codec */
    nt_enc_start(&e, nt_codec_of_net(net), &ae, &ce);
    for (int i = 0; i < 160 * 12 && nf < 12; i++)
        if (nt_enc_put(&e, (int16_t)voice(i / 8000.0), f)) {
            for (int b = 0; b < 9; b++)
                frames[nf][b] = f[b];
            nf++;
        }
    memz(&c, sizeof c);
    c.on = 1;
    c.net = (uint8_t)net;
    c.rf_modes = HSM_BIT(hsm_of(net));
    c.relay = 1;
    memz(&me, sizeof me);
    me.net = (uint8_t)net;
    format(me.call, sizeof me.call, "%s", "N0CALL");
    format(me.ref, sizeof me.ref, "%s", "XRF012");
    me.mod = 'C';
    me.src = OUR_ID;
    me.dst = TG;
    me.rptr = OUR_ID;
    me.slot = 2;
    me.cc = 1;
    hs_relay_init(&relay);
    hs_floor_init(&rfl, 3000);
    hs_rf_put(&ring, HSE_BEGIN, call_mode_of(net), 0, 0, 0, 0);
    hs_rf_put(&ring, HSE_IDS, CALL_GROUP, OUR_ID, TG, 0, 0);
    hs_rf_put(&ring, HSE_TEXT, CALL_T_SRC, 0, 0, (const uint8_t *)"N0CALL", 6);
    for (int i = 0; i < nf; i++) {
        int codec = nt_codec_of_net(net);

        if (codec == 4)
            frames[i][8] = 1;
        hs_rf_put(&ring, HSE_FRAME, codec, 0, 0, frames[i], 9);
    }
    hs_rf_put(&ring, HSE_END, 0, 0, 0, 0, 0);
    struct hs_rf_ev ev;
    uint32_t t = now;

    while (hs_rf_get(&ring, &ev)) {
        hs_relay_event(&relay, &ev, &c, 1, &rfl, t, &me, 0x4321, relay_send, 0);
        t += 20;
        pump();                         /* flush the socket */
    }
    pump_for(100);
    long in = lab_stat_int(k, "in");

    CHECK(in > 0);
    long src = lab_stat_int(k, "last_src");

    printf("%-6s RF -> network: %ld frames relayed to the lab (last_src %ld)\n", k, in, src);
    relay_sent = 0;
}

/* NET VOICE: a saved FAVORITES room routes to the right server/room/module */
static void t_netvoice(void)
{
    static const struct { const char *line; int hs; } cases[] = {
        { "D-STAR;ref;127.0.0.1;XRF012 C", HSN_DEXTRA },
        { "DMR;bm;127.0.0.1;91", HSN_DMR },
        { "YSF;room;127.0.0.1;", HSN_YSF },
        { "M17;m17;127.0.0.1;C", HSN_M17 },
        { "P25;p25;127.0.0.1;", HSN_P25 },
        { "NXDN;nx;127.0.0.1;91", HSN_NXDN },
    };

    for (unsigned i = 0; i < sizeof cases / sizeof cases[0]; i++) {
        struct nv_favs favs;
        struct settings s;

        nv_favs_clear(&favs);
        int len = 0;

        while (cases[i].line[len])
            len++;
        CHECK(nv_favs_parse(&favs, cases[i].line, len) >= 1);
        if (favs.n < 1)
            continue;
        memz(&s, sizeof s);
        CHECK_EQ(nv_dest_set(&s, &favs.v[0]), 0);
        CHECK_EQ(s.hsx_net, cases[i].hs);
        /* D-STAR carries the reflector in the room, so its host may be empty
         * (docs/NET_VOICE.md); every other network routes the host through */
        if (cases[i].hs != HSN_DEXTRA)
            CHECK(s.hsx_host[0] == '1');             /* 127.0.0.1 routed through */
        if (cases[i].hs == HSN_DMR || cases[i].hs == HSN_NXDN)
            CHECK_EQ(s.hsx_tg, TG);
        printf("NET VOICE %-6s -> net %d host %s\n", net_key(cases[i].hs), s.hsx_net, s.hsx_host);
    }
}

int main(void)
{
    if (!lab_start()) {
        printf("test_dv_lab: the lab did not start\n");
        printf("test_dv_lab: 1 checks, 1 failed\n");
        lab_stop();
        return 1;
    }
    CHECK(lab_reply_ok("PING"));
    char pin[64];

    format(pin, sizeof pin, "DMRPASS %s", PASS);
    lab_reply_ok(pin);
    format(card_pw, sizeof card_pw, "%s", PASS);

    hs_net_init();
    int nets[] = { HSN_DEXTRA, HSN_DMR, HSN_YSF, HSN_M17, HSN_P25, HSN_NXDN };

    for (unsigned i = 0; i < sizeof nets / sizeof nets[0]; i++) {
        t_link_and_hear(nets[i]);
        if (nets[i] == HSN_P25) {
            t_refl_sound(HSN_P25);
            t_impair(HSN_P25);
            t_relay_p25();
        } else if (nets[i] == HSN_NXDN) {
            CHECK_EQ(sbx_nxdn_set_layout(&nx_made_up), 0);
            t_refl_sound(HSN_NXDN);
            CHECK_EQ(sbx_nxdn_set_layout(0), 0);
        }
        if (nets[i] != HSN_P25 && nets[i] != HSN_NXDN) {
            t_impair(nets[i]);
            t_relay(nets[i]);
        }
        unlink_net();
        CHECK(!lab_linked(net_key(nets[i])));
    }
    t_netvoice();

    lab_stop();
    return check_done("test_dv_lab");
}
