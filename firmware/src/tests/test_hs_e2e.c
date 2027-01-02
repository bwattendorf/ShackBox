/* The radio's own hotspot end to end on the PC: the REAL task code
 * (app/hotspot.c, #included, and everything it runs: the links, the
 * floors, the relay, the transcoder, RF MODE AUTO, network -> RF)
 * against tools/dv_lab.py over real UDP sockets (tests/host/
 * udp_peer_host.c), as test_dv_lab.c does for the parts one by one.
 *
 * What is pretended: the receiver (a request carried out some ms later,
 * never while transmitting, refused where told), a handheld that calls in
 * one mode and is heard only while the receiver is in that mode, the
 * transmitter (keyed when tx_guard would let it: there is no RF here, and
 * nothing about a real key-up is proven), the card and the Wi-Fi switch.
 *
 * It proves the chain against a correct peer built from the same
 * documents, not that a public reflector takes it, nor the receiver's own
 * sync times (docs/HOTSPOT_AUTO.md, "On the bench").
 *
 * Call signs and ids are placeholders. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <unistd.h>
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <sys/wait.h>
#include <signal.h>
#include "host.h"
#include "rtos.h"
#include "ambe.h"
#include "c2enc.h"
#include "imbe.h"
#include "../app/hs_refl.h"
#include "../app/hbp.h"
#include "dmr_l2.h"
#include "../app/hotspot.c"
#include "../app/nt_enc.h"
#ifndef HS_OLD
#include "tx_ask.h"
#endif

#define PASS1 "passw0rd-test"           /* SETUP's: network 1's server's */
#define PASS2 "an0ther-secret"          /* HOTSPOT.TXT's, for the second DMR server */
#define OUR_ID 1234567u
#define FAR_ID 1234568u
#define HOME_HZ 145500000u
#define SPOT_HZ 438800000u

extern int udp_peer_host_full;
int hs_net_init(void);
char *strstr(const char *s, const char *what);  /* (string.h and lib.h do not go together) */

/* ------------------------------------------------------ the pretend radio */
struct radio_state radio;
struct radio_tx_state radio_tx;
volatile unsigned radio_want_seq;
volatile int radio_want_tx;
volatile int radio_tx_hotspot_why;
struct gps_state gps;
static struct {
    uint32_t hz;
    int mode, pending;                  /* ms until carried out, 0 none */
    int slow;                           /* ms a request takes, 0 the usual */
    unsigned refuse;                    /* RADIO_* bits not taken */
    int asked, keyed_asked;             /* requests, and those made while anything keyed */
    int ptt, tx_on;                     /* the operator's PTT; SET > Transmit ON */
    int src;                            /* tx_guard_keyed_src */
    int keyups, key_mode, key_pending;  /* the hotspot's key-ups, the mode of the last; a mode change under way then */
    int key_wait, taken;                /* ms until keyed; frames taken by the voc task */
    int moved_keyed;                    /* the mode or frequency changed while keyed: never */
    uint32_t at_hz;                     /* the place the hotspot's ask was checked for */
    int at_mode;
    int guard;                          /* TXG_*: radio.c refuses every ask for this */
    int keyed, keyed_off, place_refused;        /* key-ups; elsewhere than checked: never; refused for that */
} R = { .src = -1 };

int radio_ptt_held(void) { return R.ptt; }
int radio_mode_ok(int m, uint32_t hz) { return hz != 0 && m >= 0; }
void radio_request(uint32_t hz, int mode)
{
    R.asked++;
    if (radio_tx.on || radio_want_tx > 0 || R.ptt)
        R.keyed_asked++;
    R.hz = hz;
    R.mode = mode;
    R.pending = R.slow ? R.slow : 25;
    radio_want_seq++;
}
#ifdef HS_OLD
void radio_tx_ask(int seconds, int src)
#else
int radio_tx_ask_at(int seconds, int src, uint32_t hz, int mode)
#endif
{
    CHECK_EQ(src, TXG_SRC_HOTSPOT);
    if (!seconds) {
        radio_tx.on = 0;
        R.src = -1;
        R.key_wait = 0;
#ifdef HS_OLD
        return;
#else
        return 1;
#endif
    }
#ifdef HS_OLD
    R.at_hz = radio.hz;                 /* (hs_air_begin checked it just now) */
    R.at_mode = radio.mode;
#else
    R.at_hz = hz;
    R.at_mode = mode;
#endif
    CHECK(R.tx_on);
    CHECK(seconds <= 120);
#ifndef HS_OLD
    radio_tx_hotspot_why = R.guard;
    if (R.guard)
        return 1;
#endif
    R.keyups++;
    R.key_mode = radio.mode;
    R.key_pending = R.pending;
    R.key_wait = 10;
#ifndef HS_OLD
    return 1;
#endif
}
int tx_guard_enabled(void) { return R.tx_on; }
int tx_guard_keyed_src(void) { return R.src; }
void tx_guard_auto_reply(int src) { (void)src; }
static int unattended;
void tx_guard_hotspot_unattended(int on) { unattended = on; }
int tx_guard_console_ok(const char *what, int local) { (void)what; return local; }
int tx_guard_cp_on(struct tx_guard_cp_ch *c) { (void)c; return 0; }
int tx_guard_cp_vfo(void) { return 1; }
const char *tx_guard_why_text(int why) { return why == TXG_HIGH_SWR ? "high SWR (latched)" : "?"; }

/* ------------------------------------------------------ the rest of the firmware */
static struct settings S;
void settings_get(struct settings *s) { *s = S; }
void settings_set(const struct settings *s) { S = *s; }
void settings_update(int (*fn)(struct settings *s, void *arg), void *arg) { fn(&S, arg); }
static uint32_t my_ip = 0x7F000001u;
uint32_t wifi_address(int *on) { *on = 1; return my_ip; }
int web_listening(void) { return 0; }
void web_set_hotspot(int (*json)(char *out, int size)) { (void)json; }
int remote_local(void) { return 1; }
int nt_talking(void) { return 0; }
static int term;                        /* TERM on */
int nt_is_on(void) { return term; }
void nt_publish(const struct nt_ctx *x, const struct nt_tx_ctx *t) { (void)x; (void)t; }
void nt_net_run(nt_send_fn send, void *arg) { (void)send; (void)arg; }
int scout_run_running(void) { return 0; }
static int voip_on;
int as_run_on(void) { return voip_on; }
int el_run_on(void) { return 0; }
/* FM OUT: the transmitter's sound line, played at 48 kHz on the test's clock */
static struct { int src, sw, fed, loud; uint32_t t0; } FO = { -1, 0, 0, 0, 0 };
static uint32_t now;
int gen_tx_state(void) { return 0; }
int radio_tx_audio_source(int s) { FO.src = s; FO.fed = 0; FO.t0 = now; return 0; }
void tx_guard_set_hotspot_fm(int on) { FO.sw = on == 1; }
int play_ahead_ms(void) { int a = FO.fed / 48 - (int)(now - FO.t0); if (a < 0) { FO.t0 = now; FO.fed = 0; a = 0; } return a; }
int radio_tx_audio_feed(const int16_t *s, int n)
{
    CHECK_EQ(FO.src, 4);
    CHECK(radio_tx.on && R.src == TXG_SRC_HOTSPOT);
    for (int i = 0; i < n; i++)
        FO.loud += s[i] > 3000;
    FO.fed += n;
    return n;
}
static int audio_fed;
void radio_audio_use(int who, int on) { audio_fed = on ? audio_fed | who : audio_fed & ~who; }
struct tone_cfg radio_tone;
static uint32_t shift;
int radio_tx_freq(int src, uint32_t *hz, struct duplex_tx *dup) { (void)src; (void)dup; *hz = radio.hz + shift; return 0; }
static enum na_owner voice_owner;
enum na_owner na_owner(void) { return voice_owner; }
void (*volatile voc_tick_hook)(void);
volatile int voc_bench_on;
const struct dv_feed *volatile dv_feed_hotspot;
void (*volatile dv_call_tap)(int, int, uint32_t, uint32_t, const uint8_t *, int);
int call_rx_active(void) { return 0; }
static int shown_flags = -1;           /* the call display's last IDs: CALL_GROUP, CALL_CRYPT */
int call_rx_post(int type, const uint8_t *p, int n)
{
#ifndef HS_OLD
    CHECK(type & CALL_POST_NET);        /* the hotspot's: from a network */
    type &= ~CALL_POST_NET;
#endif
    if (type == 3 && n > 1)              /* CI_IDS (drivers/call_rx.h) */
        shown_flags = p[1];
    return 1;
}
#define ENC_MARK 0xEE                    /* the first byte of an encrypted DMR call's frames here */
static int spk_frames, spk_codec, enc_frames;
static void speaker(int codec, const uint8_t *b, int n) { spk_codec = codec; (void)n; spk_frames++; enc_frames += b[0] == ENC_MARK; }
void (*call_rx_frame)(int codec, const uint8_t *b, int n) = speaker;
void utc_clock_local(char *out, int size) { format(out, size, "%s", ""); }
void utc_clock_utc(char *out, int size) { format(out, size, "%s", ""); }
int same_text(const char *a, const char *b) { return !strcmp(a, b); }
/* the passwords told to the log so it never prints them: a slot a link */
static int secret_slots;
void log_secret(int slot, const char *t) { if (t) secret_slots |= 1 << slot; }

/* the card */
static struct hs_xnet xnets[HS_LINK_N];
static int have_nets;
/* the lab's ports: ours alone, as test_dv_lab, or this test from another
 * folder, may run at the same time (its lab would pass its calls to us) */
enum { P_DEXTRA, P_DMR, P_YSF, P_M17, P_P25, P_NXDN, P_DMR2 };
static int port0;
static char refl[48];
void hs_card_request(void) {}
int hs_card_done(void) { return 1; }
const struct hs_xnet *hs_card_nets(void) { return have_nets ? xnets : 0; }
const char *hs_card_refl(int *n, int *bad) { if (n) *n = 1; if (bad) *bad = 0; return refl; }
int hs_card_refl_big(void) { return 0; }
static int no_own;                      /* 1: HOTSPOT.TXT has no DMR_PASSWORD@localhost= line */
static const char *plain;               /* its DMR_PASSWORD= line, 0 none */
const char *hs_card_dmr_own(const char *host) { return host[0] == 'l' && !no_own ? PASS2 : 0; }
const char *hs_card_dmr_plain(void) { return plain; }
extern uint32_t udp_peer_host_rptk[];   /* login digests sent, a count a link */
static void card(const char *text)       /* a %d each: port0's offsets there */
{
    static char t[256];

    format(t, sizeof t, text, port0 + P_YSF, port0 + P_M17, port0 + P_DMR2, port0 + P_P25, port0 + P_NXDN);
    have_nets = hs_nets_read(t, (int)strlen(t), xnets) > 0;
}

/* ------------------------------------------------------ the handheld */
static struct {
    int hsm, left;                      /* the mode it calls in, ms left of its call; 0 off */
    int in, heard;                      /* ms the receiver has been in its mode; its call is received */
    int since, found_ms;                /* ms since it keyed; when it was heard, -1 not */
    uint32_t dst;
    int group, frame_at, lost;          /* @lost 1: its end is never heard */
    int crypt;                          /* encrypted, as its receiver says from this ms of the call on; 0 clear */
    int quiet_from, quiet_to;           /* no frame of it is given in these ms of it (not said to be clear) */
    uint32_t syncs;
    int else_where;                     /* 1: it is a repeater the radio is tuned to, not on FREQ */
} H = { .found_ms = -1 };
static uint8_t frames[HSC_C2 + 1][24][18];
static int frames_n[HSC_C2 + 1];
int dv_call_active(void) { return H.heard; }
uint32_t scanner_found_count(int mode) { return mode == hs_tune_radio(H.hsm, 0) ? H.syncs : 7; }

static int call_of(int hsm)
{
    static const uint8_t c[HSM_N] = { CALL_DSTAR, CALL_DMR, CALL_YSF, CALL_P25, CALL_NXDN48, CALL_M17 };

    return c[hsm];
}

static void ht_key(int hsm, int ms, uint32_t dst, int group)
{
    H.hsm = hsm;
    H.left = ms;
    H.dst = dst;
    H.group = group;
    H.in = H.heard = H.since = H.lost = H.crypt = H.quiet_from = H.quiet_to = 0;
    H.found_ms = -1;
}

static void tap(int type, int a, uint32_t src, uint32_t dst, const uint8_t *d, int n)
{
    if (dv_call_tap)
        dv_call_tap(type, a, src, dst, d, n);
}

static void ht_step(int ms)
{
    int here = radio.mode == hs_tune_radio(H.hsm, 0) && (H.else_where || radio.hz == (S.hsx_rx_hz ? S.hsx_rx_hz : radio.hz)) && !radio_tx.on;
    int codec = hs_codec_of(H.hsm);

    if (H.left <= 0)
        return;
    H.left -= ms;
    H.since += ms;
    if (!here) {
        H.in = 0;                       /* (a call under way is lost: the mode must not change) */
        H.heard = 0;
        return;
    }
    H.in += ms;
    if (H.in >= 30 && !(H.in % 60))
        H.syncs++;
    if (H.in >= 120 && !H.heard) {      /* a sync and a header */
        H.heard = 1;
        H.found_ms = H.since;
        H.frame_at = 0;
        tap(HSE_BEGIN, call_of(H.hsm), 0, 0, 0, 0);
        tap(HSE_IDS, (H.group ? CALL_GROUP : 0) | (H.crypt == 1 ? CALL_CRYPT : 0), OUR_ID, H.dst, 0, 0);
        tap(HSE_TEXT, CALL_T_SRC, 0, 0, (const uint8_t *)"N0CALL", 6);
    }
    if (H.heard && H.crypt > 1 && H.since - H.found_ms >= H.crypt) {
        H.crypt = 1;                    /* (its frames go on here: modes/dmr.c gives none after this) */
        tap(HSE_IDS, (H.group ? CALL_GROUP : 0) | CALL_CRYPT, OUR_ID, H.dst, 0, 0);
    }
    if (H.heard && (H.frame_at += ms) >= 20) {
        H.frame_at -= 20;
        if (codec > 0 && codec <= HSC_C2 && frames_n[codec] &&
            !(H.since - H.found_ms >= H.quiet_from && H.since - H.found_ms < H.quiet_to))
            tap(HSE_FRAME, codec, 0, 0, frames[codec][H.since / 20 % frames_n[codec]], codec == HSC_C2 ? 8 : codec == HSC_IMBE ? 18 : 9);
    }
    if (H.left <= 0 && H.heard) {
        H.heard = 0;
        if (!H.lost)
            tap(HSE_END, 0, 0, 0, 0, 0);
    }
}

/* ------------------------------------------------------ time */
static uint32_t now;
static int stranger;                    /* somebody on the channel whom no receiver of ours decodes (FM, another mode) */
#include "chan_air.h"
static void radio_step(int ms)
{
    static int voc;
    uint8_t f[18];

    chan_air_ms(ms, stranger || (H.left > 0 && radio.hz == (S.hsx_rx_hz ? S.hsx_rx_hz : radio.hz)) ? 400 : 120);
    if (R.pending && !radio_tx.on && (R.pending -= ms) <= 0) {
        R.pending = 0;
        if (!(R.refuse >> R.mode & 1)) {
            radio.hz = R.hz;
            radio.mode = R.mode;
        }
    }
    /* radio.c tx_poll: in the task that retunes, so not while that is under
       way but the moment it is done, at the new place */
    if (R.key_wait)
        R.key_wait = R.key_wait > ms ? R.key_wait - ms : 1;
    if (R.key_wait == 1 && !R.pending) {
        R.key_wait = 0;
#ifndef HS_OLD
        if (tx_ask_hotspot(1, R.at_hz, R.at_mode, radio.hz, radio.mode, radio_tx.on, 0, 0) < 0) {
            R.place_refused++;
        } else
#endif
        {
            radio_tx.on = 1;
            R.src = TXG_SRC_HOTSPOT;
            R.keyed++;
            R.keyed_off += R.at_hz != radio.hz || R.at_mode != radio.mode;
        }
    }
    if ((voc += ms) >= 20) {            /* the voc task: the feed's next frame while we send */
        voc -= 20;
        if (radio_tx.on && R.src == TXG_SRC_HOTSPOT && dv_feed_hotspot)
            if (dv_feed_hotspot->take(hs_codec_of(hs_tune_hsm(radio.mode)), f) > 0) {
                R.taken++;
                enc_frames += f[0] == ENC_MARK;
            }
    }
    if (voc_tick_hook)
        voc_tick_hook();
}

static void run(int ms)
{
    for (; ms > 0; ms -= 5) {
        int m = radio.mode, on = radio_tx.on;
        uint32_t hz = radio.hz;

        udp_peer_poll(1);
        host_rtos_ticks = now;
        pass(0);
        ht_step(5);
        radio_step(5);
        if (on && radio_tx.on && (m != radio.mode || hz != radio.hz))
            R.moved_keyed++;
        now += 5;
        usleep(5000);                   /* the lab's clock is the wall's */
    }
}

/* until @k links are linked, @ms at most */
static int linked_n(void)
{
    int n = 0;

    for (int i = 0; i < HS_LINK_N; i++)
        n += lent->k[i].link == HS_LINKED;
    return n;
}
static int wait_linked(int k, int ms)
{
    for (; ms > 0 && linked_n() < k; ms -= 50)
        run(50);
    return linked_n() >= k;
}
/* the channel free: nobody's call, the hang times over */
static void quiet(void)
{
    H.left = 0;
    run(300);
    for (int i = 0; i < 80 && (hs_floor_owner(&fl, now) != HS_SIDE_NONE || hs_mfloor_owner(&lent->mf, now, 0) != HS_MF_NONE ||
                               lent->relay.state != HSRL_IDLE || hs_net_active() || lent->ds.active); i++)
        run(50);
}

/* ------------------------------------------------------ the lab(s) */
static struct { pid_t pid; int fd; } lab[2] = { { -1, -1 }, { -1, -1 } };

static int lab_cmd(int l, const char *cmd, char *out, int cap)
{
    int n = 0, len = (int)strlen(cmd);
    char c;

    if (write(lab[l].fd, cmd, (size_t)len) != len || write(lab[l].fd, "\n", 1) != 1)
        return 0;
    while (n < cap - 1 && read(lab[l].fd, &c, 1) == 1 && c != '\n')
        out[n++] = c;
    out[n] = 0;
    return out[0] == 'O';
}

static void lab_stop(int l)
{
    char out[32];

    if (lab[l].fd >= 0) {
        lab_cmd(l, "QUIT", out, sizeof out);
        close(lab[l].fd);
    }
    if (lab[l].pid > 0) {
        for (int i = 0; i < 50; i++, usleep(20000))
            if (waitpid(lab[l].pid, 0, WNOHANG) == lab[l].pid)
                goto gone;
        kill(lab[l].pid, SIGTERM);      /* (the one this test started) */
        waitpid(lab[l].pid, 0, 0);
    }
gone:
    lab[l].fd = lab[l].pid = -1;
}

/* the second lab: another DMR server */
static int lab_start(int l)
{
    static const char *const word[] = { "dextra", "dmr", "ysf", "m17", "p25", "nxdn" };
    static char ports[7][24];
    const char *av[32];
    int pr[2], n = 0, k = 0, port = 0;
    char line[64], c;
    struct sockaddr_in a;

    if (pipe(pr))
        return 0;
#ifndef DV_LAB_PY
#define DV_LAB_PY "../tools/dv_lab.py"
#endif
    av[k++] = getenv("PYTHON") ? getenv("PYTHON") : "python3";
    av[k++] = "-I";
    av[k++] = getenv("DV_LAB_PY") ? getenv("DV_LAB_PY") : DV_LAB_PY;
    av[k++] = "--control";
    av[k++] = "0";
    av[k++] = "--quiet";
    av[k++] = "--m17-ping";
    av[k++] = "0.3";
    av[k++] = "--exit-with-parent";
    for (int i = l ? P_DMR2 : 0; i < (l ? P_DMR2 + 1 : P_DMR2); i++) {
        format(ports[i], sizeof ports[i], "%s=%d", l ? "dmr" : word[i], port0 + i);
        av[k++] = "--port";
        av[k++] = ports[i];
    }
    if (l) {
        av[k++] = "--net";
        av[k++] = "dmr";
    }
    av[k] = 0;
    fflush(0);
    if ((lab[l].pid = fork()) == 0) {
        dup2(pr[1], 1);
        close(pr[0]);
        close(pr[1]);
        execvp(av[0], (char *const *)av);
        _exit(127);
    }
    close(pr[1]);
    while (n < (int)sizeof line - 1 && read(pr[0], &c, 1) == 1 && c != '\n')
        line[n++] = c;
    line[n] = 0;
    close(pr[0]);
    if (sscanf(line, "control %d", &port) != 1) {
        waitpid(lab[l].pid, 0, 0);      /* (a port taken) */
        lab[l].pid = -1;
        return 0;
    }
    lab[l].fd = socket(AF_INET, SOCK_STREAM, 0);
    a = (struct sockaddr_in){ .sin_family = AF_INET, .sin_port = htons((uint16_t)port) };
    a.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    for (int i = 0; i < 100; i++, usleep(20000))
        if (!connect(lab[l].fd, (struct sockaddr *)&a, sizeof a)) {
            char out[32];

            return !l || lab_cmd(l, "DMRPASS " PASS2, out, sizeof out);
        }
    return 0;
}

/* a STAT value of the lab's network */
static long stat_of(int l, const char *net, const char *key)
{
    char cmd[32], out[256];
    int n = (int)strlen(key);

    format(cmd, sizeof cmd, "STAT %s", net);
    lab_cmd(l, cmd, out, sizeof out);
    for (char *p = out; *p; p++)
        if ((p == out || p[-1] == ' ') && !memcmp(p, key, (unsigned)n) && p[n] == '=')
            return atol(p + n + 1);
    return -1;
}

/* ------------------------------------------------------ a far station's call on a network */
static ambe_encoder ae;
static struct c2enc ce;
static imbe_encoder ie;
static char cmd[140000];
static int cmd_n;
static void to_cmd(void *arg, const uint8_t *p, int n)
{
    (void)arg;
    if (cmd[cmd_n - 1] != ' ')
        cmd[cmd_n++] = ';';
    for (int i = 0; i < n; i++)
        cmd_n += format(cmd + cmd_n, (int)sizeof cmd - cmd_n, "%02x", p[i]);
    cmd[cmd_n] = 0;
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

/* @ms of voice on @net of lab @l from K1ABC, stream @id: the lab sends it a
 * packet every 20 ms (a DMR or YSF packet holds 60 or 100 ms: it plays faster) */
static int net_call(int l, int net, int ms, uint32_t id)
{
    static const char *const word[] = { [HSN_DEXTRA] = "dextra", [HSN_DMR] = "dmr", [HSN_YSF] = "ysf", [HSN_M17] = "m17" };
    struct nt_tx tx;
    struct nt_tx_ctx x;
    struct nt_enc e;
    uint8_t f[9];
    char out[64];

    memset(&x, 0, sizeof x);
    x.net = (uint8_t)net;
    format(x.call, sizeof x.call, "%s", "K1ABC");
    format(x.ref, sizeof x.ref, "%s", "XRF012");
    x.mod = 'C';
    x.src = x.rptr = FAR_ID;
    x.dst = 91;
    x.slot = 2;
    x.cc = 1;
    cmd_n = format(cmd, sizeof cmd, "PLAY %s ", word[net]);
    nt_enc_start(&e, nt_codec_of_net(net), &ae, &ce);
    nt_tx_begin(&tx, &x, id);
    for (int i = 0; i < 8 * ms; i++)
        if (nt_enc_put(&e, (int16_t)voice(i / 8000.0), f))
            nt_tx_frame(&tx, f, to_cmd, 0);
    while (nt_enc_flush(&e, f))
        nt_tx_frame(&tx, f, to_cmd, 0);
    nt_tx_end(&tx, to_cmd, 0);
    return lab_cmd(l, cmd, out, sizeof out);
}

static void make_frames(void)
{
    static const uint8_t cod[] = { HSC_AMBE2, HSC_DSTAR, HSC_C2 };
    struct nt_enc e;
    uint8_t f[9];

    for (unsigned c = 0; c < sizeof cod; c++) {
        nt_enc_start(&e, cod[c], &ae, &ce);
        for (int i = 0; i < 160 * 60 && frames_n[cod[c]] < 24; i++)
            if (nt_enc_put(&e, (int16_t)voice(i / 8000.0), f)) {
                memset(frames[cod[c]][frames_n[cod[c]]], 0, 9);
                memcpy(frames[cod[c]][frames_n[cod[c]]++], f, cod[c] == HSC_C2 ? 8 : 9);
            }
        CHECK(frames_n[cod[c]] > 4);
    }
    imbe_enc_init(&ie);
    for (long i = 0; frames_n[HSC_IMBE] < 24; i++) {
        int16_t in[160];

        for (int s = 0; s < 160; s++)
            in[s] = (int16_t)voice((i * 160 + s) / 8000.0);
        frames_n[HSC_IMBE] += imbe_enc_frame18(&ie, in, frames[HSC_IMBE][frames_n[HSC_IMBE]]) != 0;
    }
}

/* ------------------------------------------------------ the settings */
static void operator_at_home(void)
{
    radio.rx = 1;
    radio.hz = HOME_HZ;
    radio.mode = RADIO_FM;
    R.pending = R.refuse = 0;
}

static void setup(int net)
{
    static const uint8_t port[] = { [HSN_DMR] = P_DMR, [HSN_YSF] = P_YSF, [HSN_M17] = P_M17 };

    hotspot_link(0);
    quiet();
    run(400);
    {   /* a socket made anew leaves its old one in the lab's list */
        char out[32];

        lab_cmd(0, "RESET dmr", out, sizeof out);
        lab_cmd(0, "RESET ysf", out, sizeof out);
    }
    operator_at_home();
    memset(&S, 0, sizeof S);
    memcpy(S.ft8_call, "N0CALL", 7);
    S.dmr_id = OUR_ID;
    memcpy(S.my_call, "N0CALL", 7);     /* SET > DV My Station whole (why_not: not) */
    S.nxdn_id = 1234;
    S.p25_id = 1234;
    S.hsx_essid = 1;
    S.hsx_slot = 2;
    S.hsx_cc = 1;
    S.hsx_tg = 91;
    S.hsx_mod = S.hs_mod = 'C';
    S.hsx_net = net == HSN_DEXTRA ? 0 : (uint8_t)net;
    memcpy(S.hs_ref, "XRF012", 6);
    memcpy(S.hsx_host, "127.0.0.1", 10);
    memcpy(S.hsx_pass, PASS1, sizeof PASS1);
    S.hsx_port = net == HSN_DEXTRA ? 0 : (uint16_t)(port0 + port[net]);
    S.hsx_rf_modes = HSM_ALL;
    S.hsx_rx_hz = SPOT_HZ;
    S.hsx_hang_s = 1;
    S.hsx_relay = 1;
    have_nets = 0;
    lent->nets.heard_mode = -1;
}

static void home_again(const char *when)
{
    int ok = radio.hz == HOME_HZ && radio.mode == RADIO_FM && !hotspot_tuned();

    if (!ok)
        printf("%s: %u Hz, mode %d, %s\n", when, (unsigned)radio.hz, radio.mode, hs_tune_text(lent->tune.state));
    CHECK(ok);
}

/* ------------------------------------------------------ the tests */

/* FIXED and one network, the default: as before there were more, and the
 * radio is never asked for a mode or frequency */
static void one_fixed(void)
{
    int asked;
    struct hotspot_nets n;

    setup(HSN_DMR);
    asked = R.asked;
    voice_owner = NA_ECHOLINK;          /* EchoLink is connected: never two voice networks at once */
    hotspot_link(1);
    CHECK_EQ(link_on, 0);
    voice_owner = NA_ALLSTAR;
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    CHECK_EQ(several, 0);
    radio.hz = SPOT_HZ;
    radio.mode = RADIO_DMR;
    ht_key(HSM_DMR, 700, 91, 1);
    run(1300);
    CHECK(stat_of(0, "dmr", "in") > 5);
    hotspot_nets_get(&n);
    CHECK_EQ(n.count, 1);
    CHECK_EQ(n.rf_auto, 0);
    CHECK_EQ(n.heard_mode, HSM_DMR);
    CHECK_EQ(n.to_link, 0);
    CHECK_EQ(n.how, HSR_SAME);
    quiet();
    spk_frames = 0;
    CHECK(net_call(0, HSN_DMR, 600, 0x1001));
    run(1000);
    CHECK(spk_frames > 10);
    hotspot_link(0);
    run(500);
    CHECK_EQ(linked_n(), 0);
    CHECK_EQ(R.asked, asked);
    CHECK_EQ(radio.hz, SPOT_HZ);        /* where the operator had it */
    CHECK_EQ(lent->mf.refused, 0);
    printf("one network, FIXED: relayed and heard, the radio never asked\n");
}

/* LINK on and RELAY on, then the radio tuned to a repeater (RPT DIR, the dial):
 * the repeater's calls are not for the network; back on FREQ, or with no FREQ
 * set, as before */
static void off_freq(void)
{
    struct hotspot_nets n;
    int in;

    setup(HSN_DMR);
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    radio.hz = SPOT_HZ + 6000000;
    radio.mode = RADIO_DMR;
    H.else_where = 1;
    in = stat_of(0, "dmr", "in");
    ht_key(HSM_DMR, 700, 91, 1);
    run(1300);
    hotspot_nets_get(&n);
    CHECK_EQ(n.heard_mode, HSM_DMR);    /* heard, */
    CHECK_EQ(stat_of(0, "dmr", "in"), in);      /* and kept here */
    CHECK_EQ(n.why, HSW_OFF_FREQ);
    /* on FREQ, tuned away during the call: the rest stays here */
    quiet();
    radio.hz = SPOT_HZ;
    ht_key(HSM_DMR, 2000, 91, 1);
    run(700);
    CHECK_EQ(lent->relay.state, HSRL_SENDING);
    radio.hz = SPOT_HZ + 6000000;
    run(200);
    CHECK_EQ(lent->relay.state, HSRL_REFUSED);
    in = stat_of(0, "dmr", "in");
    CHECK(in > 5);
    run(1500);
    CHECK_EQ(stat_of(0, "dmr", "in"), in);
    /* no FREQ set: no frequency is the wrong one, as it was */
    S.hsx_rx_hz = 0;
    run(1200);
    ht_key(HSM_DMR, 700, 91, 1);
    run(1300);
    CHECK(stat_of(0, "dmr", "in") > in + 5);
    H.else_where = 0;
    hotspot_link(0);
    run(500);
    printf("off FREQ: a repeater's calls stay off the network\n");
}

/* LIVE's START: RELAY and RF TX on for as long as LINK stays on, in RAM alone.
 * SETUP has them OFF; whatever ends it, a LINK from another page (NET VOICE's,
 * after a power-on or not) only listens */
static void live_start(void)
{
    static const char *const end[] = { "LINK off", "RADIO or TERMINAL", "TERM on elsewhere", "switched off" };

    setup(HSN_DMR);
    S.hsx_relay = S.hsx_rf_tx = 0;
    CHECK_EQ(hotspot_live_on(), 0);
    voice_owner = NA_ECHOLINK;          /* LINK refused: nothing is on */
    CHECK(hotspot_live_start() != 0);
    CHECK_EQ(hotspot_live_on(), 0);
    voice_owner = NA_NONE;
    for (unsigned i = 0; i < sizeof end / sizeof end[0]; i++) {
        CHECK_EQ(hotspot_live_start(), 0);
        CHECK_EQ(hotspot_live_on(), HS_LIVE_BOTH);
        run(100);
        CHECK(cfg.on == 1 && cfg.relay == 1 && cfg.rf_tx == 1);
        CHECK_EQ(hotspot_takes_rf(), 1);
        hotspot_link(1);                /* another room, NET VOICE: LINK stays, and it with it */
        CHECK_EQ(hotspot_live_on(), HS_LIVE_BOTH);
        CHECK(!S.hsx_relay && !S.hsx_rf_tx);    /* never saved */
        if (i == 0)
            hotspot_link(0);
        else if (i == 1)
            hotspot_live_stop(HS_LIVE_BOTH);
        else if (i == 2)
            term = 1;
        else
            hotspot_off_wait(0), off_asked = 0;
        run(100);
        term = 0;
        if (hotspot_live_on() || cfg.relay || cfg.rf_tx)
            printf("%s: still on\n", end[i]);
        CHECK_EQ(hotspot_live_on(), 0);
        CHECK(cfg.relay == 0 && cfg.rf_tx == 0);
        hotspot_link(1);                /* NET VOICE: a room, or LISTEN */
        run(100);
        CHECK(cfg.on == 1 && cfg.relay == 0 && cfg.rf_tx == 0);
        CHECK_EQ(hotspot_takes_rf(), 0);
        hotspot_link(0);
        run(100);
    }
    /* one of the two turned off in SETUP: the other stays */
    for (int which = HS_LIVE_RELAY; which <= HS_LIVE_RF_TX; which++) {
        CHECK_EQ(hotspot_live_start(), 0);
        run(100);
        hotspot_live_stop(which);
        run(100);
        CHECK_EQ(hotspot_live_on(), HS_LIVE_BOTH & ~which);
        CHECK(cfg.relay == (which != HS_LIVE_RELAY) && cfg.rf_tx == (which != HS_LIVE_RF_TX));
        term = 1;                       /* TERM ends what is left of it */
        run(100);
        term = 0;
        hotspot_live_stop(which);
        run(100);
        CHECK(hotspot_live_on() == 0 && cfg.relay == 0 && cfg.rf_tx == 0);
        hotspot_link(0);
        run(100);
    }
    /* SETUP's own, by hand: as they were, saved */
    S.hsx_relay = 1;
    hotspot_link(1);
    run(100);
    CHECK(cfg.relay == 1 && cfg.rf_tx == 0);
    hotspot_link(0);
    run(400);
}

/* AUTO finds the handheld in each mode, holds it for the call, and gives
 * the operator's frequency and mode back */
static void auto_finds(void)
{
    static const uint8_t modes[] = { HSM_DMR, HSM_YSF, HSM_M17, HSM_DSTAR, HSM_NXDN, HSM_P25 };

    setup(HSN_YSF);
    S.hsx_rf_auto = HSX_RF_AUTO;
    S.hsx_xcode = HSX_XCODE_ON;
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    run(300);
    CHECK_EQ(radio.hz, SPOT_HZ);
    CHECK_EQ(hotspot_tuned(), 1);
    for (unsigned i = 0; i < sizeof modes; i++) {
        int m = modes[i], stayed = 1;

        ht_key(m, 4500, 91, 1);
        for (int k = 0; k < 90; k++) {
            run(50);
            if (H.heard && lent->tune.a.held != 1)
                stayed = 0;
        }
        if (H.found_ms < 0)
            printf("not found: mode %d, %s, held %d, relay %d, act %u, call %d, net %d, air %d, floor %d, busy src %d\n", radio.mode,
                   hs_tune_text(lent->tune.state), lent->tune.a.held, lent->relay.state, (unsigned)(now - lent->act_ms),
                   dv_call_active(), hs_net_active(), hs_air_busy(&lent->air), hs_floor_owner(&fl, now), R.src);
        CHECK(H.found_ms >= 0);
        CHECK(H.found_ms <= 3200);              /* six modes on: at worst a whole turn */
        CHECK_EQ(stayed, 1);
        CHECK_EQ(lent->tune.a.last, m);
        CHECK_EQ(radio.mode, hs_tune_radio(m, 0));
        printf("AUTO: %-6s found after %d ms, held\n", hs_mode_name(m), H.found_ms);
        quiet();
    }
    /* the same mode again: tried first after the hang time, found at once */
    ht_key(HSM_P25, 1000, 91, 1);
    run(1000);
    CHECK(H.found_ms >= 0);
    quiet();
    hotspot_link(0);
    run(400);
    home_again("LINK off");
    CHECK_EQ(R.keyed_asked, 0);
}

/* two networks: each call to its own, one at a time, none across */
static void two_networks(void)
{
    long dmr, ysf;
    uint32_t away;
    struct hotspot_nets n;

    setup(HSN_DMR);
    card("NET2=YSF,127.0.0.1,%d\n");
    S.hsx_links = HSX_LINKS_2;
    hotspot_link(1);
    CHECK(wait_linked(2, 5000));
    CHECK_EQ(several, 1);
    radio.hz = SPOT_HZ;
    radio.mode = RADIO_DMR;
    dmr = stat_of(0, "dmr", "in");
    ysf = stat_of(0, "ysf", "in");
    ht_key(HSM_DMR, 700, 4000, 1);
    run(900);
    CHECK(stat_of(0, "dmr", "in") > dmr + 5);
    CHECK_EQ(stat_of(0, "ysf", "in"), ysf);
    quiet();
    radio.mode = RADIO_YSF;
    dmr = stat_of(0, "dmr", "in");
    ht_key(HSM_YSF, 700, 0, 1);
    run(900);
    CHECK(stat_of(0, "ysf", "in") > ysf + 2);
    CHECK_EQ(stat_of(0, "dmr", "in"), dmr);
    hotspot_nets_get(&n);
    CHECK_EQ(n.to_link, 1);
    CHECK_EQ(n.why, HSW_OK);
    quiet();

    /* a call on DMR; YSF's while it is on: turned away, to its end, and
     * never sent on to the other network */
    dmr = stat_of(0, "dmr", "in");
    ysf = stat_of(0, "ysf", "in");
    away = lent->mf.refused;
    CHECK(net_call(0, HSN_DMR, 3000, 0x2001));
    run(300);
    CHECK_EQ(hs_net_call_link(), 0);
    CHECK(net_call(0, HSN_YSF, 9000, 0x2002));  /* 90 packets, 1.8 s: past the first's end */
    run(400);
    CHECK_EQ(hs_net_call_link(), 0);
    CHECK_EQ(lent->mf.refused, away + 1);
    run(1600);
    CHECK_EQ(lent->mf.refused, away + 1);       /* once a call */
    CHECK_EQ(hs_net_call_link(), -1);           /* not begun in its middle when the channel freed */
    quiet();
    CHECK_EQ(stat_of(0, "dmr", "in"), dmr);
    CHECK_EQ(stat_of(0, "ysf", "in"), ysf);
    /* the next one is heard */
    spk_frames = 0;
    CHECK(net_call(0, HSN_YSF, 1500, 0x2003));
    run(200);
    CHECK_EQ(hs_net_call_link(), 1);
    /* the handheld while it is on: turned away */
    away = lent->mf.refused;
    radio.mode = RADIO_DMR;
    ht_key(HSM_DMR, 200, 91, 1);
    run(250);
    CHECK_EQ(lent->relay.why, HSW_FLOOR);
    CHECK_EQ(lent->mf.refused, away + 1);
    CHECK_EQ(stat_of(0, "dmr", "in"), dmr);
    quiet();
    CHECK(spk_frames > 20);
    /* a network's call while the handheld talks: turned away */
    ht_key(HSM_DMR, 1500, 91, 1);
    run(500);
    away = lent->mf.refused;
    CHECK(net_call(0, HSN_YSF, 800, 0x2004));
    run(400);
    CHECK_EQ(lent->mf.refused, away + 1);
    CHECK_EQ(hs_net_call_link(), -1);
    CHECK_EQ(lent->relay.state, HSRL_SENDING);
    quiet();
    printf("two networks: %lu calls turned away, none passed on\n", (unsigned long)lent->mf.refused);
}

/* three networks, two of them DMR with their own passwords: by talk group,
 * by its first digits, else the default; converted where the codecs differ */
static void three_networks(void)
{
    struct hotspot_nets n;
    long a, b, c;

    setup(HSN_DMR);
    card("#%d\nNET1=PREFIX=23\nNET3=M17,127.0.0.1,%d,MOD=C,DEFAULT\nNET2=DMR,localhost,%d,TG=31075,PREFIX=310\n");
    S.hsx_links = HSX_LINKS_3;
    S.hsx_xcode = HSX_XCODE_ON;
    hotspot_link(1);
    CHECK(wait_linked(3, 6000));        /* PASS2 for the second: SETUP's would be refused */
    CHECK_EQ(stat_of(1, "dmr", "naks"), 0);
    CHECK_EQ(secret_slots & 7 << LOG_SECRET_HOTSPOT, 3 << LOG_SECRET_HOTSPOT);
    radio.hz = SPOT_HZ;
    radio.mode = RADIO_DMR;
#define COUNTS() (a = stat_of(0, "dmr", "in"), b = stat_of(1, "dmr", "in"), c = stat_of(0, "m17", "in"))
    static const struct { uint32_t tg; int group, to; } t[] = {
        { 91, 1, 0 },           /* SETUP's TG */
        { 31075, 1, 1 },        /* NET2's */
        { 31012, 1, 1 },        /* its first digits */
        { 2350, 1, 0 },         /* NET1's */
        { 31075, 0, 1 },        /* a private call to NET2's own (a parrot) */
        { 9, 1, 0 },            /* no rule: a DMR network for a DMR call, the first */
    };
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        COUNTS();
        ht_key(HSM_DMR, 600, t[i].tg, t[i].group);
        run(800);
        CHECK_EQ(stat_of(0, "dmr", "in") > a, t[i].to == 0);
        CHECK_EQ(stat_of(1, "dmr", "in") > b, t[i].to == 1);
        CHECK_EQ(stat_of(0, "m17", "in"), c);
        quiet();
    }
    /* a YSF handheld: no YSF network, so the default, M17, transcoded */
    radio.mode = RADIO_YSF;
    COUNTS();
    ht_key(HSM_YSF, 1500, 0, 1);
    run(1800);
    CHECK(stat_of(0, "m17", "in") > c + 10);
    CHECK_EQ(stat_of(0, "dmr", "in"), a);
    CHECK_EQ(stat_of(1, "dmr", "in"), b);
    hotspot_nets_get(&n);
    CHECK_EQ(n.heard_mode, HSM_YSF);
    CHECK_EQ(n.to_link, 2);
    CHECK_EQ(n.how, HSR_TRANSCODE);
    CHECK_EQ(n.why, HSW_OK);
    printf("three networks: YSF heard > %s, converted, %ld packets\n", hs_net_name(n.l[n.to_link].net),
           stat_of(0, "m17", "in") - c);
    quiet();
    /* the same with XCODE off: refused, and it says why */
    S.hsx_xcode = 0;
    run(200);
    COUNTS();
    ht_key(HSM_YSF, 600, 0, 1);
    run(800);
    CHECK_EQ(stat_of(0, "m17", "in"), c);
    hotspot_nets_get(&n);
    CHECK_EQ(n.how, HSR_NONE);
    CHECK(n.why != HSW_OK);
    quiet();

    /* the link lost in a call (the Wi-Fi gone): the call ends, nothing
     * more is sent, the channel is free; back when it is back */
    radio.mode = RADIO_DMR;
    ht_key(HSM_DMR, 2500, 31075, 1);
    run(500);
    CHECK_EQ(lent->relay.state, HSRL_SENDING);
    my_ip = 0;
    run(300);
    CHECK(lent->relay.state != HSRL_SENDING);
    CHECK_EQ(linked_n(), 0);
    b = stat_of(1, "dmr", "in");
    run(1000);
    CHECK_EQ(stat_of(1, "dmr", "in"), b);
    quiet();
    CHECK_EQ(hs_mfloor_owner(&lent->mf, now, 0), HS_MF_NONE);
    my_ip = 0x7F000001u;
    CHECK(wait_linked(3, 6000));
    /* one server gone in its own call: the others go on */
    CHECK(net_call(1, HSN_DMR, 6000, 0x3001));
    run(300);
    CHECK_EQ(hs_net_call_link(), 1);
    lab_stop(1);
    run(2500);
    CHECK_EQ(hs_net_call_link(), -1);
    quiet();
    spk_frames = 0;
    CHECK(net_call(0, HSN_DMR, 600, 0x3002));
    run(700);
    CHECK(spk_frames > 5);
    quiet();
}

/* a talk group that belongs to a network which is down: not sent to the
 * other one, where it is another talk group, and the page says why; a
 * private call to an ID nobody has still goes to network 1 */
static void claimed_down(void)
{
    static const struct { uint32_t tg; int group, one; } t[] = {
        { 31075, 1, 0 }, { 31012, 1, 0 }, { 31075, 0, 0 }, { 9990, 0, 1 }, { 9, 1, 1 }, { 91, 1, 1 },
    };
    struct hotspot_nets n;

    if (lab[1].fd < 0)
        CHECK(lab_start(1));
    setup(HSN_DMR);
    card("#%d %d\nNET2=DMR,localhost,%d,TG=31075,PREFIX=310\n");
    S.hsx_links = HSX_LINKS_2;
    hotspot_link(1);
    CHECK(wait_linked(2, 6000));
    radio.hz = SPOT_HZ;
    radio.mode = RADIO_DMR;
    lab_stop(1);
    for (int i = 0; i < 1200 && linked_n() > 1; i++)
        run(50);
    CHECK_EQ(linked_n(), 1);
    for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
        long a = stat_of(0, "dmr", "in"), sent;

        ht_key(HSM_DMR, 700, t[i].tg, t[i].group);
        run(900);
        quiet();
        sent = stat_of(0, "dmr", "in") - a;
        if ((sent > 0) != t[i].one)
            printf("NET2 down, %s %lu: %ld packets to NET1\n", t[i].group ? "TG" : "ID", (unsigned long)t[i].tg, sent);
        CHECK_EQ(sent > 0, t[i].one);
        hotspot_nets_get(&n);
        CHECK_EQ(n.why, t[i].one ? HSW_OK : HSW_NO_NET);
        CHECK_EQ(n.to_link, t[i].one ? 0 : -1);
#ifndef HS_OLD
        CHECK_EQ(n.claimed, t[i].one ? -1 : 1);
#endif
    }
    CHECK(lab_start(1));
    CHECK(wait_linked(2, 65000));
    printf("a talk group of a network that is down: sent nowhere\n");
}

/* an off, or a refusal, at any moment: the operator's radio back */
static void off_restores(void)
{
    /* in the middle of a call */
    setup(HSN_DMR);
    S.hsx_rf_auto = HSX_RF_AUTO;
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    ht_key(HSM_DMR, 8000, 91, 1);
    run(3500);
    CHECK_EQ(H.heard, 1);
    CHECK_EQ(lent->relay.state, HSRL_SENDING);
    hotspot_link(0);
    run(400);
    home_again("LINK off in a call");
    /* FIXED chosen while it runs */
    quiet();
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    run(400);
    CHECK_EQ(hotspot_tuned(), 1);
    S.hsx_rf_auto = 0;
    run(300);
    home_again("FIXED chosen");
    CHECK_EQ(linked_n(), 1);            /* the hotspot goes on */
    /* every mode refused by the radio */
    S.hsx_rf_auto = HSX_RF_AUTO;
    R.refuse = 0xFFFFu & ~(1u << RADIO_FM);
    run(7000);
    home_again("all modes refused");
    CHECK_EQ(lent->tune.state, HST_NONE);
    R.refuse = 0;
    S.hsx_rf_auto = 0;
    run(200);
    /* the DMR mode alone refused: the others are used, then home */
    S.hsx_rf_auto = HSX_RF_AUTO;
    R.refuse = 1u << RADIO_DMR;
    run(4000);
    CHECK_EQ(lent->tune.state, HST_RUN);
    CHECK_EQ(lent->tune.refused, HSM_BIT(HSM_DMR));
    hotspot_link(0);
    run(400);
    home_again("one mode refused");
    R.refuse = 0;
    /* the operator tunes away: theirs, and it stays theirs */
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    run(500);
    radio_request(7074000, RADIO_USB);
    run(300);
    CHECK_EQ(hotspot_tuned(), 0);
    hotspot_link(0);
    run(400);
    CHECK_EQ(radio.hz, 7074000);
    CHECK_EQ(radio.mode, RADIO_USB);
    printf("off: the operator's frequency and mode back every time\n");
}

/* LIVE's START with AUTO on FREQ already, then RADIO: LINK off, and no
 * request from the page (hs_live_ui.c give_back): AUTO goes home, whatever
 * it was doing. With a request while it goes it takes FREQ for the
 * operator's and stays there, which is why the page asks nothing */
static void live_auto(void)
{
    static const char *const when[] = { "RADIO at once", "RADIO later", "RADIO in a call", "RADIO with a request" };

    for (int i = 0; i < 4; i++) {
        setup(HSN_DMR);
        S.hsx_rf_auto = HSX_RF_AUTO;
        hotspot_link(1);
        CHECK(wait_linked(1, 4000));
        run(500);
        CHECK_EQ(hotspot_tuned(), 1);
        CHECK_EQ(radio.hz, SPOT_HZ);
        radio_request(SPOT_HZ, RADIO_DMR);      /* START */
        CHECK_EQ(hotspot_live_start(), 0);
        run(i ? HS_TUNE_HAND_MS + 1000 : 200);
        CHECK_EQ(lent->tune.state, i ? HST_RUN : HST_HAND);
        if (i == 2) {
            ht_key(HSM_DMR, 8000, 91, 1);
            run(3500);
            CHECK_EQ(lent->relay.state, HSRL_SENDING);
        }
        hotspot_link(0);                /* RADIO */
        hotspot_live_stop(HS_LIVE_BOTH);
        if (i == 3) {
            for (int k = 0; k < 100 && lent->tune.state != HST_BACK; k++)
                run(5);
            CHECK_EQ(lent->tune.state, HST_BACK);
            radio_request(SPOT_HZ, RADIO_DMR);
        }
        run(600);
        if (i < 3)
            home_again(when[i]);
        else
            CHECK_EQ(radio.hz, SPOT_HZ);
        quiet();
    }
    S.hsx_rf_auto = 0;
    printf("LIVE with AUTO: home again after RADIO\n");
}

/* SETUP > SERVER and PORT typed */
static void to_server(const char *host, int port)
{
    char t[8];

    format(t, sizeof t, "%d", port0 + port);
    CHECK(!hs_set_field(&S, HSF_SERVER, host));
    CHECK(!hs_set_field(&S, HSF_PORT, t));
}

/* a password goes only to the server it is for: no login digest, however
 * salted, to another (the first digest a server gets can be tried offline) */
static void passwords_stay_home(void)
{
    uint32_t d0, d1;

    if (lab[1].fd < 0)                  /* (three_networks stopped it) */
        CHECK(lab_start(1));
    CHECK(stat_of(1, "dmr", "naks") >= 0);
    /* HOTSPOT.TXT's DMR_PASSWORD= is network 1's: NET2 without a line of
       its own logs in nowhere */
    setup(HSN_DMR);
    memset(S.hsx_pass, 0, sizeof S.hsx_pass);
    plain = PASS1;
    no_own = 1;
    card("#%d\n#%d\nNET2=DMR,localhost,%d,TG=31075\n");
    S.hsx_links = HSX_LINKS_2;
    d0 = udp_peer_host_rptk[0];
    d1 = udp_peer_host_rptk[1];
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    run(3000);
    CHECK(udp_peer_host_rptk[0] > d0);
    CHECK_EQ(udp_peer_host_rptk[1], d1);
    CHECK_EQ(lent->k[0].link, HS_LINKED);
    CHECK(lent->k[1].link != HS_LINKED);
    CHECK_STR(lent->k[1].why, "no password for this network");
    /* its own line: in */
    no_own = 0;
    CHECK(wait_linked(2, 4000));

    /* network 1's server changed: neither the card's nor the typed one
       goes to the new one; back at the old one it is good again */
    for (int typed = 0; typed < 2; typed++) {
        setup(HSN_DMR);
        no_own = 1;
        plain = typed ? 0 : PASS1;
        if (!typed)
            memset(S.hsx_pass, 0, sizeof S.hsx_pass);
        hotspot_link(1);
        CHECK(wait_linked(1, 4000));
        to_server("localhost", P_DMR2);
        d0 = udp_peer_host_rptk[0];
        run(3000);
        CHECK_EQ(udp_peer_host_rptk[0], d0);
        CHECK(lent->k[0].link != HS_LINKED);
        CHECK_STR(lent->k[0].why, "no password for this server");
        to_server("127.0.0.1", P_DMR);
        CHECK(wait_linked(1, 4000));
        /* and the new one's own typed for it */
        to_server("localhost", P_DMR2);
        run(500);
        CHECK(!hs_set_field(&S, HSF_PASS, PASS2));
        CHECK(wait_linked(1, 4000));
        CHECK_EQ(stat_of(1, "dmr", "naks"), 0);
    }
    /* another network's server never gets it either: NET turned round to
       DMR with the YSF reflector still in SERVER */
    setup(HSN_YSF);
    plain = PASS1;
    to_server("localhost", P_DMR2);
    S.hsx_net = 0;
    for (int i = 0; i < 6 && S.hsx_net != HSN_YSF; i++)
        hs_set_next(&S, HSF_NET);
    to_server("localhost", P_DMR2);
    while (S.hsx_net != HSN_DMR)
        hs_set_next(&S, HSF_NET);
    d0 = udp_peer_host_rptk[0];
    hotspot_link(1);
    run(3000);
    CHECK_EQ(udp_peer_host_rptk[0], d0);
    plain = 0;
    no_own = 0;
    printf("passwords: only to the server each is for\n");
}

/* a server that refuses the password has had its digest all the same: from
 * the first one sent the password is that server's, name and port, however
 * it was given: HOTSPOT.TXT's plain line on a new radio, one typed before
 * SERVER, a settings file of before with SERVER at a YSF reflector */
static void passwords_first_sent(void)
{
    static const char *const how[] = { "card", "typed before SERVER", "a file of before, on YSF" };

    if (lab[1].fd < 0)
        CHECK(lab_start(1));
    for (int w = 0; w < 6; w++) {
        const char *one = w >= 3 ? "127.0.0.1" : "localhost";   /* >= 3: another port alone */
        uint32_t d;

        setup(HSN_DMR);
        no_own = 1;
        plain = 0;
        memset(S.hsx_pass, 0, sizeof S.hsx_pass);
        memset(S.hsx_host, 0, sizeof S.hsx_host);
        S.hsx_port = 0;
        if (w % 3 == 1)
            CHECK(!hs_set_field(&S, HSF_PASS, PASS1));
        else
            plain = PASS1;
        if (w % 3 == 2) {
            S.hsx_net = HSN_YSF;
            memcpy(S.hsx_host, "ysf.example.net", 15);
            while (S.hsx_net != HSN_DMR)
                hs_set_next(&S, HSF_NET);
        }
        to_server(one, P_DMR2);         /* its password is another: refused */
        d = udp_peer_host_rptk[0];
        hotspot_link(1);
        run(2500);
        CHECK_EQ(udp_peer_host_rptk[0], d + 1);
        CHECK(lent->k[0].link != HS_LINKED);
        to_server("127.0.0.1", P_DMR);
        d = udp_peer_host_rptk[0];
        run(3000);
        if (udp_peer_host_rptk[0] != d)
            printf("%s: a second server got the digest too (%s)\n", how[w % 3], w >= 3 ? "another port" : "another host");
        CHECK_EQ(udp_peer_host_rptk[0], d);
        CHECK(lent->k[0].link != HS_LINKED);
        CHECK_STR(lent->k[0].why, "no password for this server");
        /* typed for this one: in */
        CHECK(!hs_set_field(&S, HSF_PASS, PASS1));
        CHECK(wait_linked(1, 4000));
    }
    plain = 0;
    no_own = 0;
    lab_stop(1);                        /* (its naks counted) */
    CHECK(lab_start(1));
    printf("passwords: the first server a digest is sent to keeps it, refused or not\n");
}

/* D-STAR beside DMR: its stream has its own path in the task */
static void dstar_too(void)
{
    uint32_t away;
    long d;

    setup(HSN_DMR);
    card("NET2=DEXTRA,XRF012,MOD=C\n");
    S.hsx_links = HSX_LINKS_2;
    S.hsx_xcode = HSX_XCODE_ON;
    hotspot_link(1);
    CHECK(wait_linked(2, 5000));
    spk_frames = 0;
    CHECK(net_call(0, HSN_DEXTRA, 1500, 0x61));
    run(500);
    CHECK_EQ(lent->ds.active, 1);
    away = lent->mf.refused;
    CHECK(net_call(0, HSN_DMR, 1500, 0x6001));
    run(700);
    CHECK_EQ(lent->mf.refused, away + 1);
    CHECK_EQ(hs_net_call_link(), -1);
    run(800);
    CHECK(spk_frames > 40);
    quiet();
    CHECK(net_call(0, HSN_DMR, 6000, 0x6002));
    run(300);
    CHECK_EQ(hs_net_call_link(), 0);
    CHECK(net_call(0, HSN_DEXTRA, 600, 0x62));
    run(500);
    CHECK_EQ(lent->ds.active, 0);
    CHECK_EQ(lent->mf.refused, away + 2);
    quiet();
    /* a D-STAR handheld to it, as it is */
    radio.hz = SPOT_HZ;
    radio.mode = RADIO_DV;
    d = stat_of(0, "dextra", "in");
    ht_key(HSM_DSTAR, 700, 0, 1);
    run(900);
    CHECK(stat_of(0, "dextra", "in") > d + 10);
    quiet();
    printf("D-STAR and DMR together: one at a time both ways\n");
}

/* the Wi-Fi chip without a socket for a second network: it says so, the
 * first goes on */
static void no_socket(void)
{
    struct hotspot_nets n;

    udp_peer_host_full = 1;
    setup(HSN_DMR);
    card("NET2=YSF,127.0.0.1,%d\n");
    S.hsx_links = HSX_LINKS_2;
    hotspot_link(1);
    CHECK(wait_linked(1, 4000));
    run(700);
    CHECK_EQ(linked_n(), 1);
    hotspot_nets_get(&n);
    CHECK_EQ(n.l[1].link, HS_WAITING);
    CHECK_STR(n.l[1].why, "the Wi-Fi chip has no socket free");
    spk_frames = 0;
    CHECK(net_call(0, HSN_DMR, 600, 0x4001));
    run(700);
    CHECK(spk_frames > 5);
    udp_peer_host_full = 0;
    CHECK(wait_linked(2, 4000));
    quiet();
}

/* network -> RF: only with Transmit ON, RF TX on and the lock open; in
 * AUTO the receiver goes to the handheld's mode first, and never moves
 * while keyed */
static void to_the_air(void)
{
    int k0;

    setup(HSN_DMR);
    card("NET2=YSF,127.0.0.1,%d\n");
    S.hsx_links = HSX_LINKS_2;
    S.hsx_rf_auto = HSX_RF_AUTO;
    S.hsx_rf_modes = HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF) | HSM_BIT(HSM_NXDN);
    S.hsx_rf_tx = 1;
    S.hsx_tx_mode = HSM_DMR;
    hotspot_link(1);
    CHECK(wait_linked(2, 5000));
    run(300);
    CHECK_EQ(R.keyups, 0);
    /* Transmit OFF (as at every power-on): nothing asked */
    CHECK(net_call(0, HSN_DMR, 600, 0x5001));
    run(600);
    CHECK_EQ(R.keyups, 0);
    CHECK_EQ(hotspot_tuned(), 1);
    quiet();
    R.tx_on = 1;
    /* the hotspot's lock shut: nothing */
    hotspot_tx_unlock(0, 1);
    CHECK(net_call(0, HSN_DMR, 600, 0x5002));
    run(600);
    CHECK_EQ(R.keyups, 0);
    CHECK_EQ(unattended, 0);
    quiet();
    hotspot_tx_unlock(1, 1);
    run(150);
    CHECK_EQ(unattended, 1);
    /* nothing heard yet: the TX MODE */
    CHECK(net_call(0, HSN_YSF, 2500, 0x5003));
    run(900);
    CHECK_EQ(R.keyups, 1);
    CHECK_EQ(R.key_mode, RADIO_DMR);
    CHECK_EQ(R.key_pending, 0);
    CHECK_EQ(radio_tx.on, 1);
    CHECK(R.taken > 5);
    /* another network's call meanwhile: not on the air */
    CHECK(net_call(0, HSN_DMR, 900, 0x5004));
    run(600);
    CHECK_EQ(R.keyups, 1);
    quiet();
    CHECK_EQ(radio_tx.on, 0);
    CHECK(R.taken > 40);
    /* the handheld heard in YSF: called back in YSF */
    ht_key(HSM_YSF, 3000, 0, 1);
    run(3000);
    CHECK(H.found_ms >= 0);
    quiet();
    run(1500);                          /* the finder has gone on */
    k0 = R.keyups;
    CHECK(net_call(0, HSN_DMR, 6000, 0x5005));
    run(900);
    CHECK_EQ(R.keyups, k0 + 1);
    CHECK_EQ(R.key_mode, RADIO_YSF);
    CHECK_EQ(R.key_pending, 0);
    /* LINK off while on the air: the sending ends, then home */
    CHECK_EQ(radio_tx.on, 1);
    hotspot_link(0);
    run(600);
    CHECK_EQ(radio_tx.on, 0);
    home_again("LINK off on the air");
    /* the operator's PTT: nothing is asked while it is held */
    hotspot_link(1);
    CHECK(wait_linked(2, 5000));
    run(300);
    R.ptt = 1;
    run(50);
    k0 = R.asked;
    run(1500);
    CHECK_EQ(R.asked, k0);
    R.ptt = 0;
    quiet();
    CHECK_EQ(R.keyed_asked, 0);
    CHECK_EQ(R.moved_keyed, 0);
    printf("network > RF: %d key-ups, each in the handheld's mode; no mode change while keyed\n", R.keyups);
    R.tx_on = 0;
}

/* a network call that is not on the air: the page, the console and the web
 * say the reason. A missing ID is found before the receiver is brought to
 * the mode, the channel is taken or the radio is asked */
static void why_not(void)
{
    struct hs_status s;
    char j[2048];
    int k0, a0;

    setup(HSN_DMR);
    card("NET2=YSF,127.0.0.1,%d\n");
    S.hsx_links = HSX_LINKS_2;
    S.hsx_rf_auto = HSX_RF_AUTO;
    S.hsx_rf_modes = HSM_BIT(HSM_DMR) | HSM_BIT(HSM_YSF);
    S.hsx_rf_tx = 1;
    S.hsx_tx_mode = HSM_YSF;
    S.my_call[0] = 0;
    R.tx_on = 1;
    hotspot_tx_unlock(1, 1);
    hotspot_link(1);
    CHECK(wait_linked(2, 5000));
    run(1500);                          /* the finder's turn: in DMR or YSF */
    for (int i = 0; i < 400 && !(radio.mode == RADIO_DMR && hs_tune_owned(&lent->tune)); i++)
        run(20);                        /* in DMR: a call for YSF would first take the radio there (air_begin) */
    CHECK_EQ(radio.mode, RADIO_DMR);
    k0 = R.keyups;
    a0 = (int)lent->air.calls;
    CHECK(net_call(0, HSN_DMR, 900, 0x6001));
    for (int i = 0; i < 100 && lent->air.calls == a0; i++) {
        run(10);
        CHECK_EQ(lent->wait.on, 0);     /* the receiver never asked to go there */
    }
    CHECK_EQ(R.keyups, k0);
    CHECK_EQ(lent->air.calls, a0 + 1);  /* refused at once, not after the wait for the mode */
    CHECK_EQ(lent->air.why, HSA_NO_ID);
    run(400);
    hotspot_status(&s);
    CHECK_EQ(s.rf_air, HSA_NO_ID);
    CHECK_EQ(s.rf_sub, HSM_YSF);
    CHECK_STR(s.rf_why, "no MY CALL (SET > DV My Station)");
    CHECK(web_json(j, sizeof j) > 0);
    CHECK(strstr(j, "\"rf\":\"no MY CALL (SET > DV My Station)\"") != 0);
    quiet();
    /* set: on the air, and nothing said; tx_guard's own reason when it refuses */
    memcpy(S.my_call, "N0CALL", 7);
    run(200);
    R.guard = TXG_HIGH_SWR;
    CHECK(net_call(0, HSN_DMR, 2500, 0x6002));
    run(2300);
    CHECK_EQ(R.keyups, k0);
    CHECK_EQ(lent->air.why, HSA_REFUSED);
    run(400);
    hotspot_status(&s);
    CHECK_EQ(s.rf_sub, TXG_HIGH_SWR);
    CHECK_STR(s.rf_why, "high SWR (latched)");
    quiet();
    R.guard = 0;
    CHECK(net_call(0, HSN_DMR, 1500, 0x6003));
    run(1300);
    CHECK_EQ(R.keyups, k0 + 1);
    hotspot_status(&s);
    CHECK_STR(s.rf_why, "");
    quiet();
    /* RF TX OFF: heard only, not a refusal */
    S.hsx_rf_tx = 0;
    CHECK(net_call(0, HSN_DMR, 600, 0x6004));
    run(1200);
    hotspot_status(&s);
    CHECK_STR(s.rf_why, "");
    quiet();
    hotspot_link(0);
    run(600);
    home_again("why not");
    R.tx_on = 0;
    hotspot_tx_unlock(0, 1);
    R.keyups = 0;                       /* (to_the_air counts its own) */
    printf("a call not on the air says why: no MY CALL, high SWR\n");
}

/* a D-STAR reflector's call that goes away with its link (LINK OFF, another
 * module, another network, switching off): what is on the air of it ends
 * at once, and a key-up that waits for the radio's mode is forgotten */
static void drop_way(int way)
{
    if (way == 0)
        hotspot_link(0);
    else if (way == 1)
        S.hs_mod = 'D';
    else if (way == 2)
        S.hsx_net = HSN_DMR, S.hsx_port = (uint16_t)(port0 + P_DMR);
    else
        off_asked = 1;
}

static void dextra_dropped(void)
{
    static const char *const how[] = { "LINK OFF", "another module", "another network", "switching off" };

    for (int way = 0; way < 4; way++)
        for (int waits = 0; waits < 2; waits++) {
            int k0, t, still;

            setup(HSN_DEXTRA);
            S.hsx_rf_tx = 1;
            S.hsx_tx_mode = HSM_DSTAR;
            S.hsx_rf_auto = waits ? HSX_RF_AUTO : 0;
            S.hsx_rf_modes = HSM_BIT(HSM_DSTAR) | HSM_BIT(HSM_DMR);
            if (!waits) {
                radio.hz = S.hsx_rx_hz;
                radio.mode = RADIO_DV;
            }
            R.tx_on = 1;
            hotspot_tx_unlock(1, 1);
            hotspot_link(1);
            CHECK(wait_linked(1, 6000));
            lent->tune.a.last = -1;     /* (a handheld of an earlier part: the TX MODE is meant) */
            run(waits ? 800 : 300);
            for (t = 0; waits && t < 3000 && radio.mode != RADIO_DMR; t += 5)
                run(5);
            k0 = R.keyups;
            R.slow = waits ? 500 : 0;
            CHECK(net_call(0, HSN_DEXTRA, 4000, 0x71u + 16u * (uint32_t)way + (uint32_t)waits));
            if (waits) {
                for (t = 0; t < 400 && !lent->wait.on; t += 5)
                    run(5);
                CHECK_EQ(lent->wait.on, 1);
                CHECK_EQ(R.keyups, k0);
            } else {
                run(900);
                CHECK_EQ(R.keyups, k0 + 1);
                CHECK_EQ(radio_tx.on, 1);
            }
            drop_way(way);
            for (still = 0; still < 3000 && (waits ? lent->wait.on : lent->air.state != HSA_IDLE); still += 5)
                run(5);
            if (still > 900 || (waits && R.keyups != k0))
                printf("%s, %s: %d ms more, %d key-ups after\n", how[way], waits ? "waiting for the mode" : "on the air", still,
                       waits ? R.keyups - k0 : 0);
            CHECK(still <= 900);
            run(1200);
            CHECK_EQ(R.keyups, k0 + !waits);
            CHECK_EQ(radio_tx.on, 0);
            CHECK_EQ(lent->ds.active, 0);
            R.slow = 0;
            off_asked = off_done = 0;
            S.hs_mod = 'C';
            quiet();
        }
    R.keyups = 0;
    R.tx_on = 0;
    hotspot_tx_unlock(0, 1);
    hotspot_link(0);
    run(300);
    operator_at_home();
}

/* a network call at the moment the radio goes home (FIXED chosen in AUTO):
 * keyed on the hotspot's frequency, where it was checked, or not at all */
static void keyed_where_checked(void)
{
    int n = 0, off = R.keyed_off, was = R.keyed, no = R.place_refused;

    for (int d = 170; d >= 0; d -= 5) {
        setup(HSN_DMR);
        radio.hz = 145670000;           /* the operator's own: DMR elsewhere */
        radio.mode = RADIO_DMR;
        S.hsx_rf_auto = HSX_RF_AUTO;
        S.hsx_rf_modes = HSM_BIT(HSM_DMR);
        S.hsx_rf_tx = 1;
        S.hsx_tx_mode = HSM_DMR;
        R.tx_on = 1;
        hotspot_tx_unlock(1, 1);
        hotspot_link(1);
        CHECK(wait_linked(1, 6000));
        run(800);
        S.hsx_rf_auto = 0;
        run(d);
        CHECK(net_call(0, HSN_DMR, 900, 0x7000 + (uint32_t)d));
        run(500);
        n++;
        quiet();
        CHECK_EQ(radio_tx.on, 0);
        hotspot_link(0);
        run(300);
    }
    if (R.keyed_off != off)
        printf("%d of %d key-ups elsewhere than checked\n", R.keyed_off - off, R.keyed - was);
    CHECK_EQ(R.keyed_off, off);
#ifndef HS_OLD
    CHECK(R.place_refused > no);        /* the moment was hit */
#endif
    CHECK_EQ(R.moved_keyed, 0);
    printf("%d calls while the radio goes home: %d keyed, %d refused at the key-up for the place\n", n, R.keyed - was,
           R.place_refused - no);
    R.keyups = 0;
    R.tx_on = 0;
    hotspot_tx_unlock(0, 1);
    operator_at_home();
}

/* ------------------------------------------------------ P25 and NXDN reflectors' calls */
/* @frames of a P25 call from 4242 to TG 10200, encrypted from frame @crypt
 * on (as its records say it; -1 never): the lab sends one every 20 ms */
static int p25_call(int frames, int crypt)
{
    static imbe_encoder e;
    int16_t in[160];
    uint8_t f18[18], v[HS_IMBE_BITS], p[32];
    char out[64];

    imbe_enc_init(&e);
    cmd_n = format(cmd, sizeof cmd, "PLAY p25 ");
    to_cmd(0, p, sbx_p25_build(-1, 0, 0, 0, p, sizeof p));
    for (long i = 0, k = 0; k < frames; i++) {
        int n;

        for (int s = 0; s < 160; s++)
            in[s] = (int16_t)voice((i * 160 + s) / 8000.0);
        if (!imbe_enc_frame18(&e, in, f18))
            continue;
        hs_imbe_pack(f18, v);
        n = sbx_p25_build((int)(k % 18), v, 4242, 10200, p, sizeof p);
        if (crypt >= 0 && k >= crypt && k % 18 == 2)
            p[3] |= 0x40;               /* the service options */
        if (crypt >= 0 && k >= crypt && k % 18 == 14)
            p[1] = 0xAA;                /* the algorithm */
        to_cmd(0, p, n);
        k++;
    }
    to_cmd(0, p, sbx_p25_build(18, 0, 0, 0, p, sizeof p));
    return lab_cmd(0, cmd, out, sizeof out);
}

/* records @from to @from + @n - 1 of a P25 call and its end: the service
 * options' encrypted bit @svc, the algorithm @alg (0x80 clear) from record
 * @since on (clear before); the two records that say it lost before @lost */
static int p25_said(int from, int n, int svc, int alg, int since, int lost)
{
    static imbe_encoder e;
    int16_t in[160];
    uint8_t f18[18], v[HS_IMBE_BITS], p[32];
    char out[64];

    imbe_enc_init(&e);
    cmd_n = format(cmd, sizeof cmd, "PLAY p25 ");
    for (long i = 0, k = from; k < from + n; i++) {
        int len;

        for (int s = 0; s < 160; s++)
            in[s] = (int16_t)voice((i * 160 + s) / 8000.0);
        if (!imbe_enc_frame18(&e, in, f18))
            continue;
        hs_imbe_pack(f18, v);
        len = sbx_p25_build((int)(k % 18), v, 4242, 10200, p, sizeof p);
        if (k % 18 == 2 && svc && k >= since)
            p[3] |= 0x40;
        if (k % 18 == 14 && k >= since)
            p[1] = (uint8_t)alg;
        if (k >= lost || (k % 18 != 2 && k % 18 != 14))
            to_cmd(0, p, len);
        k++;
    }
    to_cmd(0, p, sbx_p25_build(18, 0, 0, 0, p, sizeof p));
    return lab_cmd(0, cmd, out, sizeof out);
}

int hs_net_unit_crypt(int link);        /* tests/host/hs_net_unit.c: 1 encrypted, 0 clear, -1 not said */

/* an encrypted P25 call, however it is joined, whatever is lost of it: not
 * a frame to the speaker, no key-up, as P25 or converted; one that says so
 * only later: nothing after that; a clear one from its start: all of it */
static void p25_encrypted(void)
{
    static const struct { const char *what; int from, n, svc, alg, since, lost; } t[] = {
        { "joined at 3, over at 13", 3, 11, 1, 0xAA, 0, 0 },
        { "joined at 15, over at 1", 15, 5, 1, 0xAA, 0, 0 },
        { "service options clear, algorithm AA", 0, 120, 0, 0xAA, 0, 0 },
        { "service options clear, algorithm 00", 0, 60, 0, 0x00, 0, 0 },
        { "first superframe's two records lost", 0, 120, 1, 0xAA, 0, 18 },
        { "a whole call", 0, 120, 1, 0xAA, 0, 0 },
        { "clear, then encrypted", 0, 120, 0, 0xAA, 18, 0 },
        { "clear", 0, 60, 0, 0x80, 0, 0 },
    };

    setup(HSN_DMR);
    S.hsx_net = HSN_P25;
    S.hsx_port = (uint16_t)(port0 + P_P25);
    S.hsx_xcode = HSX_XCODE_ON;
    hotspot_link(1);
    CHECK(wait_linked(1, 6000));
    radio.hz = SPOT_HZ;
    for (int m = 0; m < 3; m++) {       /* RF off; on, as P25; on, converted to DMR */
        S.hsx_rf_tx = m > 0;
        S.hsx_tx_mode = m == 2 ? HSM_DMR : HSM_P25;
        radio.mode = m == 2 ? RADIO_DMR : RADIO_P25;
        R.tx_on = m > 0;
        hotspot_tx_unlock(m > 0, 1);
        run(200);
        for (unsigned i = 0; i < sizeof t / sizeof t[0]; i++) {
            int k0 = R.keyups, clear = t[i].alg == 0x80, turns = t[i].since > 0, known = 0, after = 0;

            spk_frames = R.taken = 0;
            CHECK(p25_said(t[i].from, t[i].n, t[i].svc, t[i].alg, t[i].since, t[i].lost));
            for (int k = 0; k < (t[i].n * 20 + 700) / 5; k++) {
                int was = R.taken + spk_frames;

                run(5);
                if (known)
                    after += R.taken + spk_frames - was;
                known |= hs_net_unit_crypt(0) == 1;
            }
            if (!clear && !turns && (spk_frames || R.taken || R.keyups != k0))
                printf("ENCRYPTED, %s, TX %d: speaker %d, key-ups %d, to RF %d\n", t[i].what, m, spk_frames,
                       R.keyups - k0, R.taken);
            CHECK_EQ(after, 0);
            CHECK_EQ(R.keyups - k0, m > 0 && (clear || turns));
            if (!clear && !turns)
                CHECK_EQ(spk_frames + R.taken, 0);
            else if (clear)
            {
                if (m ? R.taken < 55 : spk_frames != 60)
                    printf("clear, TX %d: speaker %d, to RF %d, air why %s, dropped %u, underruns %u\n", m, spk_frames,
                           R.taken, hs_air_why_text(lent->air.why), (unsigned)lent->air.dropped, (unsigned)lent->air.underruns);
                CHECK(m ? R.taken >= 55 : spk_frames == 60);
            }
            else
                CHECK(spk_frames + R.taken > 5 && spk_frames + R.taken <= 32);
            CHECK_EQ(radio_tx.on, 0);
            quiet();
            run(1100);
        }
    }
    S.hsx_rf_tx = 0;
    R.tx_on = 0;
    R.keyups = 0;                       /* (to_the_air counts its own) */
    hotspot_tx_unlock(0, 1);
    printf("P25 encrypted: not a frame to the speaker or to RF, however it is joined\n");
}

/* ---- encrypted DMR: the bursts of a call made here, for what net_call's
 * framer never says ---- */
struct dmr_said {
    int from, n;                        /* its voice bursts, from this place on */
    int options, since;                 /* its LC's service options (0x40 encrypted) from this burst on, clear before */
    int header, pi, end;                /* sent: its LC header, a PI header after it, its terminator */
    int lc_bad;                         /* its embedded LCs can not be read */
};

static void dmr_pkt(const uint8_t *burst, int ft, int dt, uint32_t id, uint32_t src)
{
    uint8_t p[HBP_DMRD_LEN];
    struct hbp_dmrd d;

    memset(&d, 0, sizeof d);
    d.src = src;
    d.dst = 91;
    d.rptr = FAR_ID;
    d.slot = 2;
    d.frame_type = (uint8_t)ft;
    d.dtype = (uint8_t)dt;
    d.stream = id;
    d.burst = burst;
    to_cmd(0, p, hbp_dmrd(p, &d));
}

static void dmr_add(const struct dmr_said *w, uint32_t id, uint32_t src)
{
    static const uint8_t lcss[6] = { 0, DMR_LCSS_FIRST, DMR_LCSS_CONT, DMR_LCSS_CONT, DMR_LCSS_LAST, DMR_LCSS_SINGLE };
    uint8_t l[9], full[12], b[DMR_BURST_BYTES], frag[4][4], none[4] = { 0 }, f[3][9];

    dmr_lc_make(l, DMR_FLCO_GROUP, (uint8_t)(w->since ? 0 : w->options), 91, src);
    if (w->header) {
        dmr_full_lc_make(l, DMR_MASK_VOICE_LC_HEADER, full);
        dmr_burst_data(b, full, 1, DMR_DT_VOICE_LC_HEADER, DMR_SYNC_BS_DATA);
        dmr_pkt(b, HBP_FT_DATA_SYNC, DMR_DT_VOICE_LC_HEADER, id, src);
    }
    if (w->pi) {
        memset(full, 0x21, sizeof full);
        dmr_burst_data(b, full, 1, DMR_DT_PI_HEADER, DMR_SYNC_BS_DATA);
        dmr_pkt(b, HBP_FT_DATA_SYNC, DMR_DT_PI_HEADER, id, src);
    }
    for (int i = w->from; i < w->from + w->n; i++) {
        int v = i % 6, enc = (w->options & 0x40 || w->pi) && i >= w->since;

        dmr_lc_make(l, DMR_FLCO_GROUP, (uint8_t)(i / 6 * 6 >= w->since ? w->options : 0), 91, src);
        dmr_emb_lc_make(l, frag);
        if (w->lc_bad)
            for (int k = 0; k < 4; k++)
                frag[k][0] ^= 0xFF, frag[k][2] ^= 0x3C;
        for (int k = 0; k < 3; k++) {
            memcpy(f[k], frames[HSC_AMBE2][(i * 3 + k) % frames_n[HSC_AMBE2]], 9);
            f[k][0] = enc ? ENC_MARK : f[k][0] == ENC_MARK ? 0 : f[k][0];
        }
        if (!v)
            dmr_burst_voice_sync(b, (const uint8_t(*)[9])f, DMR_SYNC_BS_VOICE);
        else
            dmr_burst_voice_emb(b, (const uint8_t(*)[9])f, 1, 0, lcss[v], v < 5 ? frag[v - 1] : none);
        dmr_pkt(b, v ? HBP_FT_VOICE : HBP_FT_VOICE_SYNC, v, id, src);
    }
    if (w->end) {
        dmr_lc_make(l, DMR_FLCO_GROUP, (uint8_t)w->options, 91, src);
        dmr_full_lc_make(l, DMR_MASK_TERMINATOR_LC, full);
        dmr_burst_data(b, full, 1, DMR_DT_TERMINATOR_LC, DMR_SYNC_BS_DATA);
        dmr_pkt(b, HBP_FT_DATA_SYNC, DMR_DT_TERMINATOR_LC, id, src);
    }
}

/* an encrypted DMR call, however it is joined and whatever is lost of it:
 * from the network not a frame to the speaker, no key-up, no frame on the
 * air, as DMR or converted; from the handheld nothing to a network */
static void dmr_encrypted(void)
{
    static const struct { const char *what; struct dmr_said w; } t[] = {
        { "a whole call", { 0, 24, 0x40, 0, 1, 0, 1, 0 } },
        { "a PI header alone", { 0, 24, 0, 0, 1, 1, 1, 0 } },
        { "joined at 3", { 3, 24, 0x40, 0, 0, 0, 1, 0 } },
        { "joined at 0, over at 4", { 0, 4, 0x40, 0, 0, 0, 0, 0 } },
        { "nothing says it", { 0, 24, 0x40, 0, 0, 0, 0, 1 } },
        { "clear, then encrypted", { 0, 36, 0x40, 6, 1, 0, 1, 0 } },
        { "clear", { 0, 12, 0, 0, 1, 0, 1, 0 } },
        { "clear, joined at 2", { 2, 16, 0, 0, 0, 0, 1, 0 } },
    };
    struct hotspot_nets nets;
    uint32_t id = 0x9000;
    char out[64];
    long in;

    setup(HSN_DMR);
    S.hsx_xcode = HSX_XCODE_ON;
    hotspot_link(1);
    CHECK(wait_linked(1, 6000));
    radio.hz = SPOT_HZ;
    for (int m = 0; m < 3; m++) {       /* RF off; on, as DMR; on, converted to D-STAR */
        S.hsx_rf_tx = m > 0;
        S.hsx_tx_mode = m == 2 ? HSM_DSTAR : HSM_DMR;
        radio.mode = m == 2 ? RADIO_DV : RADIO_DMR;
        R.tx_on = m > 0;
        hotspot_tx_unlock(m > 0, 1);
        run(200);
        for (unsigned i = 0; i < sizeof t / sizeof t[0] + 6; i++) {
            int mixed = (int)i - (int)(sizeof t / sizeof t[0]);
            int k0 = R.keyups, clear, turns;

            if (mixed >= 0 && m != 1)
                continue;
            spk_frames = R.taken = enc_frames = 0;
            shown_flags = -1;
            cmd_n = format(cmd, sizeof cmd, "PLAY dmr ");
            if (mixed < 0) {
                dmr_add(&t[i].w, ++id, FAR_ID);
            } else {                    /* a clear one over at each place, its end lost; at once an encrypted one, its header lost */
                struct dmr_said a = { 0, 7 + mixed, 0, 0, 1, 0, 0, 0 }, b = { 0, 24, 0x40, 0, 0, 0, 1, 0 };

                dmr_add(&a, ++id, FAR_ID);
                dmr_add(&b, ++id, FAR_ID + 1);
            }
            CHECK(lab_cmd(0, cmd, out, sizeof out));
            run(2600);
            clear = mixed < 0 && !(t[i].w.options & 0x40) && !t[i].w.pi;
            turns = mixed >= 0 || t[i].w.since > 0;
            if ((!turns && enc_frames) || (!clear && !turns && R.keyups != k0))
                printf("ENCRYPTED DMR, %s, TX %d: speaker %d, key-ups %d, to RF %d\n", mixed < 0 ? t[i].what : "after a clear one",
                       m, spk_frames, R.keyups - k0, R.taken);
            CHECK_EQ(R.keyups - k0, m > 0 && (clear || turns));
            if (!clear && !turns)
                CHECK_EQ(spk_frames + R.taken, 0);
            if (mixed >= 0) {           /* the clear one's alone */
                CHECK_EQ(enc_frames, 0);
                CHECK_EQ(R.taken, 3 * (7 + mixed));
            } else if (turns) {         /* the superframe that says it had begun: none after it said so */
                CHECK(spk_frames + R.taken > 5 && spk_frames + R.taken <= 30);
            } else if (clear) {
                int all = t[i].w.header ? 36 : 3 * (16 + 2 - 10 + 5);

                CHECK_EQ(enc_frames, 0);
                CHECK(m == 2 ? R.taken >= all - 4 && R.taken <= all + 4 : spk_frames + R.taken == all);
            }
            if (mixed < 0 && i != 3)    /* (3 is over before anything is known: not shown) */
                CHECK_EQ(shown_flags, CALL_GROUP | (clear || t[i].w.lc_bad ? 0 : CALL_CRYPT));
            CHECK_EQ(radio_tx.on, 0);
            quiet();
        }
    }
    S.hsx_rf_tx = 0;
    R.tx_on = 0;
    R.keyups = 0;                       /* (to_the_air counts its own) */
    hotspot_tx_unlock(0, 1);
    /* the handheld's: to DMR, and to YSF (the same codec, another frame) */
    for (int m = 0; m < 2; m++) {
        const char *net = m ? "ysf" : "dmr";

        setup(m ? HSN_YSF : HSN_DMR);
        hotspot_link(1);
        CHECK(wait_linked(1, 6000));
        radio.hz = SPOT_HZ;
        radio.mode = RADIO_DMR;
        run(1200);
        for (int k = 0; k < 4; k++) {   /* group, private, found out during it, clear */
            in = stat_of(0, net, "in");
            ht_key(HSM_DMR, 1200, k == 1 ? 3100002 : 91, k != 1);
            H.crypt = k < 2 ? 1 : k == 2 ? 400 : 0;
            run(700);
            hotspot_nets_get(&nets);
            if (k < 3) {
                CHECK_EQ(nets.heard_mode, HSM_DMR);
                CHECK_EQ(nets.why, HSW_PRIV);
                CHECK_EQ(nets.how, HSR_NONE);
                CHECK_EQ(nets.to_link, -1);
            } else {
                CHECK_EQ(nets.why, HSW_OK);
            }
            if (k == 2) {
                long at = stat_of(0, net, "in");

                CHECK(at > in + 3);
                run(500);
                CHECK_EQ(stat_of(0, net, "in"), at);
            }
            run(900);
            if (k < 2)
                CHECK_EQ(stat_of(0, net, "in"), in);
            if (k == 3)
                CHECK(stat_of(0, net, "in") > in + 8);
            quiet();
        }
    }
    printf("DMR encrypted: nothing to the speaker, to RF or to a network, however it is joined\n");
}

/* a handheld's clear DMR call whose frames come late, or stop for a while,
 * because it has not said (again) that it is clear: relayed, as it is and
 * converted, from its first frame on, and again after the break as another
 * call; one that never says it holds no transcoder and not the channel */
static void dmr_waits(void)
{
    static const struct { int from, to; } q[] = { { 0, 0 }, { 0, 1200 }, { 0, 1600 }, { 0, 5000 }, { 800, 2000 }, { 800, 3200 }, { 0, 99999 } };
    static const struct { int net; const char *word; int ms; } net[] = { { HSN_YSF, "ysf", 100 }, { HSN_DEXTRA, "dextra", 20 } };

    for (int m = 0; m < 2; m++) {
        setup(net[m].net);
        S.hsx_xcode = HSX_XCODE_ON;
        hotspot_link(1);
        CHECK(wait_linked(1, 6000));
        radio.hz = SPOT_HZ;
        radio.mode = RADIO_DMR;
        run(1200);
        for (unsigned i = 0; i < sizeof q / sizeof q[0]; i++) {
            long in = stat_of(0, net[m].word, "in"), got, want;
            uint32_t sent = lent->relay.sent, lends = lent->xtap.slot.calls;
            int never = q[i].to > 90000, len = never ? 6000 : 1600 + (q[i].to - q[i].from) + 120;
            int turns = never ? 0 : q[i].from && q[i].to - q[i].from >= HS_FLOOR_LOST_MS ? 2 : 1;

            ht_key(HSM_DMR, len, 91, 1);
            H.quiet_from = q[i].from;
            H.quiet_to = q[i].to;
            if (q[i].from && turns == 2) {
                run(120 + q[i].to - 300);
                CHECK_EQ(lent->xtap.slot.lent, 0);      /* in the break: nothing lent, the channel free */
                CHECK_EQ(lent->relay.state, HSRL_HEARD);
                run(len - (120 + q[i].to - 300));
            } else {
                run(len);
            }
            run(900);
            got = stat_of(0, net[m].word, "in") - in;
            want = never ? 0 : 1600 / net[m].ms;
            if (never ? got != 0 : got < want - 2 || got > want + 3 * turns + 2)
                printf("DMR to %s, no frame from %d to %d ms: %ld packets, about %ld wanted\n", net[m].word, q[i].from, q[i].to, got, want);
            CHECK(never ? got == 0 : got >= want - 2 && got <= want + 3 * turns + 2);
            CHECK_EQ(lent->relay.sent - sent, (uint32_t)turns);
            CHECK_EQ(lent->xtap.slot.calls - lends, m ? (uint32_t)turns : 0);
            CHECK_EQ(lent->xtap.slot.lent, 0);
            CHECK_EQ(lent->relay.state, HSRL_IDLE);
            CHECK_EQ(radio_tx.on, 0);
            quiet();
        }
    }
    printf("a DMR call that says late that it is clear: relayed and converted from then on\n");
}

/* @n packets of an NXDN call from 4321: who is talking, nothing more */
static int nxdn_call(int n)
{
    uint8_t p[43] = { 'N', 'X', 'D', 'N', 'D', 4321 >> 8, 4321 & 255, 0, 91, 1 };
    char out[64];

    cmd_n = format(cmd, sizeof cmd, "PLAY nxdn ");
    for (int i = 0; i < n; i++) {
        p[9] = i == n - 1 ? 9 : 1;
        to_cmd(0, p, sizeof p);
    }
    cmd_n += format(cmd + cmd_n, (int)sizeof cmd - cmd_n, " 80");
    return lab_cmd(0, cmd, out, sizeof out);
}

static uint32_t heard_id(int *active)
{
    struct hs_heard_list hl;

    hs_net_heard(&hl);
    *active = hl.n ? hl.h[0].active : 0;
    return hl.n ? hl.h[0].id : 0;
}

/* a P25 reflector beside DMR and NXDN: heard as any network's, one call at a
 * time both ways; an encrypted call and NXDN's are shown, played and passed
 * on to nobody, and hold up nobody; nothing is sent to P25 while that is
 * not proven */
static void p25_too(void)
{
    long dmr, nx, voc;
    uint32_t away;
    int on, k0;

    setup(HSN_DMR);
    card("#%d %d %d\nNET2=P25,127.0.0.1,%d\nNET3=NXDN,127.0.0.1,%d,TG=91\n");
    S.hsx_links = HSX_LINKS_3;
    S.hsx_xcode = HSX_XCODE_ON;
    hotspot_link(1);
    CHECK(wait_linked(3, 6000));
    radio.hz = SPOT_HZ;
    radio.mode = RADIO_DMR;
    dmr = stat_of(0, "dmr", "in");
    nx = stat_of(0, "nxdn", "in");

    /* its call, with sound; DMR's meanwhile and the handheld's: turned away */
    spk_frames = 0;
    away = lent->mf.refused;
    CHECK(p25_call(80, -1));
    run(500);
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(heard_id(&on), 4242);
    CHECK_EQ(on, 1);
    CHECK_EQ(shown_flags, CALL_GROUP);
    CHECK_EQ(hs_mfloor_owner(&lent->mf, now, 0), HS_MF_NET);
    CHECK(net_call(0, HSN_DMR, 900, 0x6001));
    run(300);
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(lent->mf.refused, away + 1);
    ht_key(HSM_DMR, 200, 91, 1);
    run(250);
    CHECK_EQ(lent->relay.why, HSW_FLOOR);
    CHECK_EQ(lent->mf.refused, away + 2);
    quiet();
    CHECK_EQ(spk_codec, 3);
    CHECK_EQ(spk_frames, 80);
    CHECK_EQ(stat_of(0, "dmr", "in"), dmr);
    CHECK_EQ(stat_of(0, "nxdn", "in"), nx);

    /* its call while DMR's is on: turned away to its end, not begun in the
     * middle when the channel is free */
    away = lent->mf.refused;
    CHECK(net_call(0, HSN_DMR, 1500, 0x6002));
    run(200);
    CHECK_EQ(hs_net_call_link(), 0);
    CHECK(p25_call(120, -1));
    for (int i = 0; i < 26; i++) {
        run(100);
        CHECK(hs_net_call_link() != 1);
    }
    CHECK_EQ(lent->mf.refused, away + 1);
    CHECK_EQ(spk_codec, 1);
    quiet();
    /* and while the handheld talks */
    ht_key(HSM_DMR, 1500, 91, 1);
    run(500);
    away = lent->mf.refused;
    CHECK(p25_call(30, -1));
    run(500);
    CHECK_EQ(lent->mf.refused, away + 1);
    CHECK_EQ(hs_net_call_link(), -1);
    CHECK_EQ(lent->relay.state, HSRL_SENDING);
    quiet();

    /* encrypted: shown as that, not one frame played, the channel free: the
     * handheld gets through while it is on, and so does DMR's call */
    dmr = stat_of(0, "dmr", "in");
    spk_frames = 0;
    away = lent->mf.refused;
    CHECK(p25_call(150, 0));
    run(400);
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(shown_flags, CALL_GROUP | CALL_CRYPT);
    CHECK_EQ(hs_mfloor_owner(&lent->mf, now, 0), HS_MF_NONE);
    ht_key(HSM_DMR, 700, 91, 1);
    run(600);
    CHECK_EQ(lent->relay.state, HSRL_SENDING);
    CHECK_EQ(spk_frames, 0);
    quiet();
    CHECK(stat_of(0, "dmr", "in") > dmr + 5);
    dmr = stat_of(0, "dmr", "in");
    CHECK(p25_call(150, 0));
    run(400);
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(spk_frames, 0);
    CHECK(net_call(0, HSN_DMR, 900, 0x6003));
    run(300);
    CHECK_EQ(hs_net_call_link(), 0);
    CHECK_EQ(lent->mf.refused, away);           /* nobody was: the encrypted one only gave way */
    quiet();
    CHECK(spk_frames > 10);
    CHECK_EQ(spk_codec, 1);             /* DMR's only */
    CHECK_EQ(stat_of(0, "dmr", "in"), dmr);
    /* found to be encrypted after it began: no more of it, the channel let go */
    spk_frames = 0;
    CHECK(p25_call(260, 14));
    run(700);
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(shown_flags, CALL_GROUP | CALL_CRYPT);
    CHECK_EQ(spk_frames, 0);            /* (only its service options had said clear) */
    quiet();
    run(5000);
    CHECK(p25_call(260, 32));
    run(500);
    CHECK_EQ(shown_flags, CALL_GROUP);
    CHECK_EQ(hs_mfloor_owner(&lent->mf, now, 0), HS_MF_NET);
    run(600);
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(shown_flags, CALL_GROUP | CALL_CRYPT);
    on = spk_frames;
    CHECK(on > 0 && on <= 32);
    run(1700);                          /* (its hang time) */
    CHECK_EQ(hs_net_call_link(), 1);
    CHECK_EQ(spk_frames, on);
    CHECK_EQ(hs_mfloor_owner(&lent->mf, now, 0), HS_MF_NONE);
    CHECK(net_call(0, HSN_DMR, 600, 0x6004));
    run(300);
    CHECK_EQ(hs_net_call_link(), 0);
    quiet();
    run(2500);

    /* NXDN's: who is talking, no sound, nobody held up */
    spk_frames = 0;
    CHECK(nxdn_call(25));
    run(500);
    CHECK_EQ(hs_net_call_link(), 2);
    CHECK_EQ(heard_id(&on), 4321);
    CHECK_EQ(on, 1);
    CHECK_EQ(hs_mfloor_owner(&lent->mf, now, 0), HS_MF_NONE);
    CHECK_EQ(spk_frames, 0);
    CHECK(p25_call(40, -1));
    run(300);
    for (int i = 0; i < 10 && hs_net_call_link() != 1; i++)
        run(50);                        /* a busy computer's lab begins late (GitHub's) */
    CHECK_EQ(hs_net_call_link(), 1);
    run(100);
    CHECK_EQ(hs_net_call_link(), 1);    /* and NXDN's, still coming, does not take it back */
    quiet();
    CHECK_EQ(spk_frames, 40);
    run(1500);

    /* a P25 handheld: to P25 only once that is proven (the console's bench
     * switch); until then as with no P25 network: the default, converted */
    CHECK_EQ(frames_n[HSC_IMBE] > 4, 1);
    radio.mode = RADIO_P25;
    voc = stat_of(0, "p25", "voice");
    dmr = stat_of(0, "dmr", "in");
    ht_key(HSM_P25, 700, 10200, 1);
    run(900);
    CHECK_EQ(stat_of(0, "p25", "voice"), voc);
    CHECK(stat_of(0, "dmr", "in") > dmr + 5);
    CHECK_EQ(lent->nets.to_link, 0);
    CHECK_EQ(lent->nets.how, HSR_TRANSCODE);
    quiet();
    dmr = stat_of(0, "dmr", "in");
    hs_net_proven(HSN_P25, HS_TO_NET, 1);
    ht_key(HSM_P25, 700, 10200, 1);
    run(900);
    CHECK(stat_of(0, "p25", "voice") > voc + 15);
    CHECK_EQ(stat_of(0, "p25", "badrec"), 0);
    CHECK_EQ(stat_of(0, "dmr", "in"), dmr);
    CHECK_EQ(lent->nets.to_link, 1);
    CHECK_EQ(lent->nets.how, HSR_SAME);
    quiet();
    hs_net_proven(HSN_P25, HS_TO_NET, 0);

    /* on the air, everything unlocked: P25's voice as DMR; not an encrypted
     * one's, nor NXDN's; one found out later: the sending ends */
    radio.mode = RADIO_DMR;
    S.hsx_rf_tx = 1;
    S.hsx_tx_mode = HSM_DMR;
    R.tx_on = 1;
    hotspot_tx_unlock(1, 1);
    run(200);
    k0 = R.keyups;
    CHECK(p25_call(60, 0));
    run(1400);
    CHECK_EQ(R.keyups, k0);
    quiet();
    CHECK(nxdn_call(10));
    run(900);
    CHECK_EQ(R.keyups, k0);
    quiet();
    R.taken = 0;
    CHECK(p25_call(80, -1));
    run(900);
    CHECK_EQ(R.keyups, k0 + 1);
    CHECK_EQ(R.key_mode, RADIO_DMR);
    CHECK_EQ(radio_tx.on, 1);
    CHECK(R.taken > 5);
    quiet();
    CHECK_EQ(radio_tx.on, 0);
    CHECK_EQ(R.keyups, k0 + 1);
    CHECK(p25_call(60, 14));
    run(1400);
    CHECK_EQ(R.keyups, k0 + 1);
    quiet();
    run(1100);
    CHECK(p25_call(200, 32));
    run(550);
    CHECK_EQ(R.keyups, k0 + 2);
    run(1200);
    CHECK_EQ(hs_net_call_link(), 1);    /* still talking there */
    CHECK_EQ(radio_tx.on, 0);
    run(1500);
    CHECK_EQ(R.keyups, k0 + 2);
    quiet();
    CHECK_EQ(R.moved_keyed, 0);
    R.tx_on = 0;
    hotspot_tx_unlock(0, 1);
    R.keyups = 0;                       /* (to_the_air counts its own) */
    printf("P25 beside DMR and NXDN: %d frames heard of one call, encrypted: none\n", 80);
}

/* the console's words, and switching off (app exit, restart, power): the
 * networks told, the radio back, before hotspot_off_wait returns */
static void console_and_exit(void)
{
    cmd_hotspot(0, 0);
    CHECK_EQ(hotspot_tuned(), 1);
    off_asked = 1;                      /* hotspot_off_wait, the task run here */
    for (int i = 0; i < 100 && !off_done; i++)
        run(10);
    CHECK_EQ(off_done, 1);
    home_again("switched off");
    CHECK_EQ(linked_n() && udp_peer_any(), 0);
    run(100);
    CHECK_EQ(stat_of(0, "ysf", "clients"), 0);
    CHECK_EQ(stat_of(0, "dmr", "clients"), 0);
}

/* FM IN (hs_fm.h): a plain FM handheld's voice on SETUP's FREQ to the
 * network, converted, with our own ID; and everything that must keep an open
 * squelch from going there. Nothing keys, nothing moves the radio */
static void fm_step(int ms, int open)
{
    static long at;

    for (; ms > 0; ms -= 5) {
        radio.squelch_open = open;
        for (int i = 0; i < 80 && (audio_fed & RADIO_AUDIO_HSFM); i++, at++)
            hotspot_fm_sample((int16_t)(open ? ((at / 40 & 1) ? 6000 : -6000) + ((at / 23 & 1) ? 2000 : -2000) : 0));
        run(5);
    }
}

/* FM OUT: a DMR network's call decoded and sent in plain FM; its own lock,
 * the sound line ours for the call only, the call sign at the end */
static void fm_out(void)
{
    int k0;

    setup(HSN_DMR);
    S.hsx_rf_modes = HSM_BIT(HSM_FM);
    S.hsx_rf_tx = 1;
    S.hsx_tx_mode = HSM_FM;
    S.hsx_xcode = HSX_XCODE_ON;
    S.hsx_rx_hz = HOME_HZ;
    R.tx_on = 1;
    hotspot_tx_unlock(1, 1);
    hotspot_link(1);
    CHECK(wait_linked(1, 5000));
    run(1500);
    CHECK_EQ(radio.mode, RADIO_FM);
    CHECK_EQ(hotspot_fm_unlocked(), 1);             /* open as it ships, since its bench */
    hotspot_fm_unlock(0, 0);
    run(200);
    k0 = R.keyups;
    CHECK(net_call(0, HSN_DMR, 1500, 0x7F01));      /* FM OUT's lock shut */
    run(1800);
    CHECK_EQ(R.keyups, k0);
    CHECK_EQ(FO.src, -1);
    quiet();
    CHECK_EQ(hotspot_fm_unlock(1, 1), 0);
    run(200);                                       /* (the settings are looked at ten times a second) */
    voip_on = 1;                                    /* AllStarLink on: never joined */
    CHECK(net_call(0, HSN_DMR, 1500, 0x7F02));
    run(1800);
    CHECK_EQ(R.keyups, k0);
    CHECK_EQ(lent->air.why, HSA_VOIP);
    voip_on = 0;
    quiet();
    shift = 600000;                                 /* a repeater shift: refused */
    CHECK(net_call(0, HSN_DMR, 1500, 0x7F03));
    run(1800);
    CHECK_EQ(R.keyups, k0);
    CHECK_EQ(lent->air.why, HSA_DUPLEX);
    shift = 0;
    quiet();
    CHECK(net_call(0, HSN_DMR, 2000, 0x7F04));
    run(1500);
    CHECK_EQ(R.keyups, k0 + 1);
    CHECK(radio_tx.on);
    CHECK_EQ(FO.src, 4);
    CHECK_EQ(FO.sw, 1);
    run(1500);
    CHECK(radio_tx.on);                             /* the voice is over, the call sign still going */
    run(8000);
    CHECK(!radio_tx.on);
    CHECK_EQ(lent->air.why, HSA_SENT);
    CHECK_EQ(lent->fmo.ids, 1);
    CHECK(lent->fmo.frames > 60);
    CHECK(FO.loud > 10000);
    CHECK_EQ(FO.src, -1);                           /* the microphone's again */
    CHECK_EQ(FO.sw, 0);
    CHECK_EQ(radio.mode, RADIO_FM);
    quiet();
    CHECK(net_call(0, HSN_DMR, 4000, 0x7F05));      /* the lock shut on the air: off at once */
    run(1500);
    CHECK_EQ(R.keyups, k0 + 2);
    CHECK(radio_tx.on);
    hotspot_fm_unlock(0, 0);
    run(400);
    CHECK(!radio_tx.on);
    CHECK_EQ(FO.src, -1);
    run(4000);
    CHECK_EQ(R.keyups, k0 + 2);
    quiet();
    hotspot_link(0);
    run(600);
    R.tx_on = 0;
    hotspot_tx_unlock(0, 1);
    R.keyups = 0;
    printf("network > FM: %lu frames of voice, the call sign after\n", (unsigned long)lent->fmo.frames);
}

/* somebody on the channel whom no receiver of ours decodes (#308), seen by
 * the S-meter alone: a network call is not sent over him. It waits 2 s,
 * without what is said meanwhile; then it is dropped, and why is said */
static void over_nobody(void)
{
    int k0;

    setup(HSN_DMR);
    S.hsx_rf_tx = 1;
    S.hsx_tx_mode = HSM_DMR;
    S.hsx_rf_modes = HSM_BIT(HSM_DMR);
    radio.hz = S.hsx_rx_hz;
    radio.mode = RADIO_DMR;
    R.tx_on = 1;
    hotspot_tx_unlock(1, 1);
    hotspot_link(1);
    CHECK(wait_linked(1, 5000));
    run(1500);
    k0 = R.keyups;
    CHECK(net_call(0, HSN_DMR, 1500, 0x7E01));      /* clear: at once */
    run(700);
    CHECK_EQ(R.keyups, k0 + 1);
    quiet();
    stranger = 1;
    run(1000);
    CHECK(net_call(0, HSN_DMR, 12000, 0x7E02));     /* he stays: never (the lab plays it in 4 s) */
    run(1000);
    CHECK_EQ(lent->wait.on && lent->wait.chan, 1);
    run(1800);
    CHECK_EQ(lent->wait.on, 0);
    CHECK_EQ(lent->air.why, HSA_CHANNEL);
    run(3000);
    CHECK_EQ(R.keyups, k0 + 1);
    quiet();
    CHECK(net_call(0, HSN_DMR, 1000, 0x7E03));      /* over while it waits: never sent later */
    run(1600);
    stranger = 0;
    run(3000);
    CHECK_EQ(R.keyups, k0 + 1);
    CHECK_EQ(lent->air.why, HSA_CHANNEL);
    quiet();
    stranger = 1;
    run(1000);
    CHECK(net_call(0, HSN_DMR, 5000, 0x7E04));      /* he leaves in time: the rest of it goes */
    run(900);
    CHECK_EQ(R.keyups, k0 + 1);
    stranger = 0;
    run(900);
    CHECK_EQ(R.keyups, k0 + 2);
    CHECK_EQ(radio_tx.on, 1);
    quiet();
    hotspot_link(0);
    run(600);
    R.tx_on = 0;
    hotspot_tx_unlock(0, 1);
    R.keyups = 0;
}

static void fm_in(void)
{
    static const char *const what[] = { "off FREQ", "no tone squelch", "a shift", "AllStar on", "DMR", "FM IN off", "RF MODE AUTO", "no FREQ" };
    long was;
    int k0 = R.keyups;

    for (int n = 0; n < 2; n++) {
        const char *net = n ? "ysf" : "dmr";

        setup(n ? HSN_YSF : HSN_DMR);
        S.hsx_rf_modes = HSM_BIT(HSM_FM);
        S.hsx_xcode = HSX_XCODE_ON;
        radio_tone.mode = TONE_TSQL;
        radio.hz = SPOT_HZ;
        radio.mode = RADIO_FM;
        hotspot_link(1);
        CHECK(wait_linked(1, 6000));
        fm_step(300, 0);
        CHECK(audio_fed & RADIO_AUDIO_HSFM);
        CHECK_EQ(lent->nets.fm_why, HFM_OK);
        was = stat_of(0, net, "in");
        fm_step(1500, 1);
        CHECK_EQ(lent->nets.fm_state, HFS_TALK);
        CHECK_EQ(lent->relay.state, HSRL_SENDING);
        fm_step(700, 0);
        CHECK_EQ(lent->relay.state, HSRL_IDLE);
        CHECK_EQ(lent->xtap.slot.lent, 0);
        CHECK_EQ(lent->nets.heard_mode, HSM_FM);
        CHECK_EQ(lent->nets.how, HSR_TRANSCODE);
        CHECK_EQ(lent->nets.why, HSW_OK);
        CHECK(stat_of(0, net, "in") - was >= (n ? 15 : 25));    /* 100 ms, 60 ms a packet */
        /* the conditions, one at a time; the last talk is cut where it stops being so */
        for (int w = 0; w < 8 && !n; w++) {
            fm_step(1200, 0);
            fm_step(500, 1);
            CHECK_EQ(lent->relay.state, HSRL_SENDING);
            if (w == 0) radio.hz = SPOT_HZ + 12500;
            if (w == 1) radio_tone.mode = TONE_TONE;
            if (w == 2) shift = 600000;
            if (w == 3) voip_on = 1;
            if (w == 4) radio.mode = RADIO_DMR;
            if (w == 5) S.hsx_rf_modes = HSM_BIT(HSM_DMR);
            if (w == 6) S.hsx_rf_auto = HSX_RF_AUTO;
            if (w == 7) S.hsx_rx_hz = 0;
            fm_step(300, 1);
            if (lent->relay.state != HSRL_IDLE || (audio_fed & RADIO_AUDIO_HSFM))
                printf("FM IN, %s: still going\n", what[w]);
            CHECK_EQ(lent->relay.state, HSRL_IDLE);
            CHECK_EQ(audio_fed & RADIO_AUDIO_HSFM, 0);
            was = stat_of(0, net, "in");
            fm_step(700, 1);
            CHECK_EQ(stat_of(0, net, "in"), was);
            CHECK_EQ(lent->nets.fm_state, HFS_IDLE);
            radio.hz = SPOT_HZ;
            radio_tone.mode = TONE_DTCS;
            shift = 0;
            voip_on = 0;
            radio.mode = RADIO_FM;
            S.hsx_rf_modes = HSM_BIT(HSM_FM);
            S.hsx_rf_auto = 0;
            S.hsx_rx_hz = SPOT_HZ;
        }
    }
    /* XCODE off, RELAY off: heard, said why, not sent */
    fm_step(1500, 0);
    was = stat_of(0, "ysf", "in");
    S.hsx_xcode = 0;
    fm_step(800, 1);
    CHECK_EQ(lent->nets.why, HSW_CODEC);
    fm_step(700, 0);
    S.hsx_xcode = HSX_XCODE_ON;
    S.hsx_relay = 0;
    fm_step(800, 1);
    CHECK_EQ(lent->nets.why, HSW_RELAY_OFF);
    fm_step(700, 0);
    CHECK_EQ(stat_of(0, "ysf", "in"), was);
    /* LINK off: the receive audio is asked for no more */
    hotspot_link(0);
    fm_step(600, 1);
    CHECK_EQ(audio_fed, 0);
    radio_tone.mode = TONE_OFF;
    radio.squelch_open = 0;
    CHECK_EQ(R.keyups, k0);
    CHECK_EQ(radio_tx.on, 0);
    quiet();
    operator_at_home();
}

static const struct { const char *name; void (*run)(void); } parts[] = {
    { "fm", fm_in },
    { "fm_out", fm_out },
    { "over_nobody", over_nobody },
#define PART(f) { #f, f }
    PART(one_fixed), PART(off_freq), PART(live_start),
    PART(auto_finds),
    PART(two_networks),
    PART(three_networks),
    PART(passwords_stay_home),
    PART(passwords_first_sent),
    PART(claimed_down),
    PART(p25_too),
    PART(p25_encrypted),
    PART(dmr_encrypted),
    PART(dmr_waits),
    PART(dstar_too),
    PART(no_socket),
    PART(off_restores),
    PART(live_auto),
    PART(keyed_where_checked),
    PART(dextra_dropped),
    PART(why_not),
    PART(to_the_air),                   /* (console_and_exit begins where it stops) */
    PART(console_and_exit),
};

static int listed(const char *list, const char *name)
{
    size_t n = strlen(name);

    for (; *list; list++) {
        if (!strncmp(list, name, n) && (!list[n] || list[n] == ','))
            return 1;
        while (*list && *list != ',')
            list++;
        if (!*list)
            break;
    }
    return 0;
}

int main(void)
{
    setvbuf(stdout, 0, _IOLBF, 0);
    make_frames();
    for (int i = 0; i < 20 && lab[0].fd < 0; i++) {     /* seven ports free */
        port0 = 33000 + (int)(((unsigned)getpid() + 131u * (unsigned)i) % 3000u) * 8;
        if (lab_start(0) && !lab_start(1))
            lab_stop(0);
    }
    format(refl, sizeof refl, "XRF012,127.0.0.1,%d,DEXTRA\n", port0 + P_DEXTRA);
    CHECK(lab[0].fd >= 0 && lab[1].fd >= 0);
    CHECK(PASS2[0] != 0);
    operator_at_home();
    hotspot_open();
    CHECK(task != 0);
    if (!task)
        return check_done("test_hs_e2e");
    host_ticks = 0;
    /* E2E_ONLY=name or name,name: those parts alone, in this order (by hand:
     * the whole takes a quarter of an hour, its parts side by side minutes) */
    for (unsigned i = 0; i < sizeof parts / sizeof parts[0]; i++)
        if (!getenv("E2E_ONLY") || listed(getenv("E2E_ONLY"), parts[i].name))
            parts[i].run();
    lab_stop(0);
    lab_stop(1);
    return check_done("test_hs_e2e");
}
