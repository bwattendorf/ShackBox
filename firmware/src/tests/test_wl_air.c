/* wl_air: Winlink over ARDOP from CONNECT to the closing ID, the radio's
 * own code whole: the mail session (apps/winlink/wl_run.c) through its
 * modem (wl_link_ardop.c), ardop.c's task, ardop_tx.c, gen_tx.c and
 * tx_guard.c, with the library's PC build (crates/ardop, crates/winlink).
 * The gateway is a second process: the library's ARDOP listening, and its
 * gateway role of B2F; the air between them is sound, 10 ms at a time,
 * half duplex, with noise. Nothing is transmitted.
 *
 * - a gateway that scans (deaf for the first 12 s), takes a 1.2 s leader
 *   and half a second to answer, and allows 2000 Hz where we ask for 500:
 *   the secure login, three messages of ours and one of its, DISC, the
 *   closing ID, no key-down over tx_guard's 9 s;
 * - the gateway hangs up in the middle: it gets its END, we say why, our
 *   mail is still in the outbox, and the ID goes out;
 * - a gateway that refuses the bandwidth, and nobody there at all: said in
 *   words; ten calls, no more;
 * - STOP on the page while calling: the calls stop, the ID goes out;
 * - somebody talking on the frequency since before CONNECT (#308: the first
 *   call went out over him): not one call, said in words after half a
 *   minute; a steady carrier the same; he stops: then we call; the page's
 *   CALL ANYWAY: then we call at once.
 *
 * Calls made up (N0CALL, K1ABC); the password is made up too. */
#define WL_AIR
#include "test_wl_run.c"
#include <math.h>
#include "ardop.h"
#include "dig_cfg2.h"
#include "shackbox_ardop.h"
#include "wl_air.h"

/* what wl_link_ardop.c takes of the page's side */
void dig_cfg2_load(struct dig_cfg2 *c)
{
    memset(c, 0, sizeof *c);
    c->ardop.bw = ARDOP_BW_DEFAULT;
}
const char *lang_str(unsigned id) { (void)id; return "text"; }

/* ------------------------------------------------------------ the gateway (a child process) */

enum { GW_SLOW = 256, GW_CUTS = 512, GW_FORCED = 1024 };
enum { GW_CONNECTED = 1, GW_LOGIN = 2, GW_DONE = 4, GW_END = 8 };      /* its exit */
#define TURN_MS 500
#define DEAF_MS 12000

static int all(int fd, void *b, int n, int wr)
{
    for (int k = 0; k < n;) {
        int r = (int)(wr ? write(fd, (char *)b + k, (size_t)(n - k)) : read(fd, (char *)b + k, (size_t)(n - k)));

        if (r <= 0)
            return -1;
        k += r;
    }
    return 0;
}

static int noise(void)
{
    static uint32_t x = 2463534242u;
    int s = 0;

    for (int k = 0; k < 4; k++) {       /* nearly Gaussian, about 20 dB under the signal */
        x ^= x << 13, x ^= x >> 17, x ^= x << 5;
        s += (int)(x % 1201) - 600;
    }
    return s;
}

static void gate_run(int fd, int mode)
{
    static const struct sbx_wl_store_ops ops = {
        0, g_outbox_len, g_outbox_info, g_outbox_read, g_outbox_result, g_inbox_offer,
        g_inbox_write, g_inbox_read, g_inbox_done, g_password,
    };
    int16_t in[AIR_BLK], out[AIR_BLK];
    uint8_t b[256], pend[256];
    int pend_n = 0, bits = 0, sending = 0, frames = 0, ev, err, n, mail = 0, taken = 0;
    uint32_t now = 0, hold = 0, cut_ms = 0;

    far_mode = 0;
    far_msg_n = sbx_wl_msg_begin(far_msg, sizeof far_msg, "GWMSG0000001", 2026, 12, 18, 12, 0, "K1ABC",
                                 "Net tonight", "K1ABC");
    sbx_wl_msg_to("N0CALL");
    sbx_wl_msg_body((const uint8_t *)"Net at 0200Z on the usual frequency.\r\n", 38);
    far_msg_n = sbx_wl_msg_finish();
    far_cmsg_n = sbx_wl_compress(far_msg, far_msg_n, far_cmsg, sizeof far_cmsg);
    sbx_wl_set_store(&ops);
    sbx_wl_config(SBX_WL_GATEWAY, "K1ABC-10", "", "", 0, 0);
    sbx_wl_set_challenge("23753528");
    sbx_ardop_init("K1ABC-10", 2000, mode & GW_FORCED ? 1 : 0);
    if (mode & GW_SLOW)
        sbx_ardop_leader(1200);
    while (!all(fd, in, sizeof in, 0)) {
        now += 10;
        memset(out, 0, sizeof out);
        if (!sending && !(mode & GW_SLOW && now < DEAF_MS)) {
            sbx_ardop_rx_push(in, AIR_BLK, now);
            if (sbx_ardop_rx_frames() != frames) {
                frames = sbx_ardop_rx_frames();
                hold = now + (mode & GW_SLOW ? TURN_MS : 50);
            }
        }
        if (!sending && (int32_t)(now - hold) >= 0 && sbx_ardop_tx_poll(now) == 1)
            sending = 1;
        if (sending && sbx_ardop_tx_audio(out, AIR_BLK) < AIR_BLK) {
            sending = 0;
            sbx_ardop_tx_done(now);
        }
        while ((ev = sbx_ardop_event()) > 0) {
            if (ev == SBX_ARDOP_EV_CONNECTED) {
                bits |= GW_CONNECTED;
                sbx_wl_start(now);
                mail = 1;
            } else if (ev == SBX_ARDOP_EV_DISCONNECTED && cut_ms && now - cut_ms < 8000) {
                bits |= GW_END;         /* its DISC answered, not repeated to the last */
            }
        }
        if (mail) {
            while ((n = sbx_ardop_read(b, sizeof b)) > 0) {
                sbx_wl_rx(b, n);
                taken += n;
            }
            if (!pend_n)
                pend_n = sbx_wl_tx(pend, sizeof pend);
            if (pend_n > 0 && (n = sbx_ardop_send(pend, pend_n)) > 0) {
                memmove(pend, pend + n, (size_t)(pend_n - n));
                pend_n -= n;
            }
            sbx_wl_tick(now, !sbx_ardop_tx_pending());
            while ((ev = sbx_wl_event(0, &err)) > 0)
                if (ev == SBX_WL_EV_LOGGED_IN)
                    bits |= GW_LOGIN;
            if (sbx_wl_state() == 6)
                bits |= GW_DONE;
            if (mode & GW_CUTS && taken > 300 && !cut_ms) {
                cut_ms = now;
                sbx_ardop_disconnect(now);
            }
        }
        for (int i = 0; i < AIR_BLK; i++)
            out[i] = (int16_t)(out[i] * 3 / 4 + noise());
        if (all(fd, out, sizeof out, 1))
            break;
    }
    _exit(bits);
}

static int air_fd;
static pid_t air_pid;

static void gate_start(int mode)
{
    int sv[2];

    CHECK_EQ(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
    fflush(stdout);
    air_pid = fork();
    if (!air_pid) {
        close(sv[0]);
        gate_run(sv[1], mode);
    }
    close(sv[1]);
    air_fd = sv[0];
}

static int gate_end(void)
{
    int status = 0;

    close(air_fd);
    waitpid(air_pid, &status, 0);
    return WIFEXITED(status) ? WEXITSTATUS(status) : -1;
}

/* somebody else on the frequency, as loud as the gateway */
enum { ALONE, TALKING, WHISTLING };
static int other;

static void other_on(int16_t *b)
{
    static double pitch, t;

    for (int i = 0; i < AIR_BLK && other; i++) {
        double a = 0, v;

        t += 1.0 / 12000;
        if (other == TALKING) {         /* syllables and a breath of 1.3 s in every 5 */
            pitch += 2 * 3.14159265358979 * (130 + 25 * sin(4.4 * t)) / 12000;
            for (int h = 3; h < 20; h++)
                a += sin(h * pitch) / (1 + fabs(h - 6) * 0.5);
            a *= fmod(t, 5) > 3.7 ? 0 : fmod(t, 0.27) < 0.18 ? 2500 : 200;
        } else {
            a = 9000 * sin(2 * 3.14159265358979 * 1430 * t);
        }
        v = b[i] + a;
        b[i] = (int16_t)(v > 32767 ? 32767 : v < -32768 ? -32768 : v);
    }
}

static int16_t heard[AIR_BLK];
static int disc_sent;
static int gate_deaf;                   /* nothing of ours reaches it */

/* 10 ms of everything, as the app's tasks would have it */
static void tick(void)
{
    int16_t out[AIR_BLK];
    struct wl_status s;

    air_radio_tick(heard, out);
    for (int i = 0; i < AIR_BLK; i++)
        out[i] = (int16_t)((gate_deaf ? 0 : out[i] * 3 / 4) + noise());
    if (all(air_fd, out, sizeof out, 1) || all(air_fd, heard, sizeof heard, 0))
        CHECK(!"the gateway is there");
    other_on(heard);
    wl_poll();
    wl_status(&s);
    if (s.want_disc && !disc_sent) {    /* as wl_ui_update() */
        disc_sent = 1;
        wl_modem.disconnect();
    }
}

static struct ardop_status a_now(void)
{
    struct ardop_status s;

    ardop_status(&s);
    return s;
}

/* CONNECT as the page's key has it, to the end of the mail and then of the
 * ARDOP session. The mail session's WLX_*; *@ms how long */
static int mail_run(int stop_after_ms, uint32_t *ms)
{
    uint32_t t0 = host_rtos_ticks;
    int x;

    for (int i = 0; i < 50; i++)
        tick();
    air_touch();
    CHECK_EQ(wl_modem.connect("K1ABC-10"), 0);
    disc_sent = 0;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    while (now_st().job == WLJ_CONNECT && host_rtos_ticks - t0 < 1800000u) {
        tick();
        if (stop_after_ms && host_rtos_ticks - t0 > (uint32_t)stop_after_ms) {
            wl_ask_stop();              /* the page's STOP */
            wl_modem.disconnect();
            stop_after_ms = 0;
        }
    }
    x = now_st().session;
    *ms = host_rtos_ticks - t0;
    for (int i = 0; i < 3000 && a_now().state != ARDOP_IDLE; i++)
        tick();
    for (int i = 0; i < 100; i++)
        tick();
    CHECK_EQ(a_now().state, ARDOP_IDLE);
    CHECK_EQ(a_now().id_state, 2);      /* ARDOP_ID_SENT */
    CHECK(!air_keyed());
    CHECK(!air_session_limit());
    printf("wl_air: [%s] after %u s, %d frames of ours\n", now_st().line, (unsigned)(*ms / 1000), a_now().frames_sent);
    return x;
}

static void air(void)
{
    static char body[1600];
    uint32_t ms;
    int bits;

    make_card();
    fresh_station();
    wl_password_set(PASS);
    air_radio_init("N0CALL");
    open_page();
    for (int i = 0; i < (int)sizeof body - 1; i++)
        body[i] = (char)(i % 60 == 59 ? '\n' : 'a' + (i * i / 7 + i) % 26);
    CHECK_EQ(wl_ask_compose("K1ABC", "Hello from the field", "All well here.", UTC), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(wl_ask_compose("K1ABC", "A longer one", body, UTC + 60), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(wl_ask_compose("K1ABC", "And a third", "73", UTC + 120), 0);
    CHECK_EQ(finish(), WLR_OK);
    CHECK_EQ(wl_modem.open(), 0);

    /* a gateway set to 2000 Hz and nothing else */
    gate_start(GW_FORCED);
    CHECK_EQ(mail_run(0, &ms), WLX_FAILED);
    CHECK_STR(now_st().line, "ARDOP: the gateway refused the bandwidth");
    bits = gate_end();
    CHECK_EQ(bits & GW_CONNECTED, 0);

    /* STOP while it calls a gateway that is still scanning */
    gate_start(GW_SLOW);
    CHECK_EQ(mail_run(7000, &ms), WLX_FAILED);
    CHECK_STR(now_st().line, "Stopped");
    CHECK(ms < 9000);
    gate_end();

    /* the gateway hangs up in the middle of our mail */
    gate_start(GW_CUTS);
    CHECK_EQ(mail_run(0, &ms), WLX_FAILED);
    CHECK_STR(now_st().line, "Connection lost: disconnected");
    bits = gate_end();
    CHECK(bits >= 0 && (bits & GW_LOGIN));
    CHECK(bits >= 0 && (bits & GW_END));
    CHECK_EQ(now_st().n[WL_OUT], 3);
    CHECK_EQ(now_st().n[WL_SENT], 0);

    /* the whole session */
    gate_start(GW_SLOW);
    CHECK_EQ(mail_run(0, &ms), WLX_DONE);
    CHECK_STR(now_st().line, "Done: 3 sent, 1 received");
    bits = gate_end();
    CHECK(bits >= 0 && (bits & GW_LOGIN));
    CHECK(bits >= 0 && (bits & GW_DONE));
    CHECK_EQ(now_st().n[WL_OUT], 0);
    CHECK_EQ(now_st().n[WL_SENT], 3);
    CHECK_EQ(now_st().n[WL_IN], 1);
    CHECK_EQ(a_now().bandwidth, 500);
    CHECK_EQ(a_now().why, 0);
    printf("wl_air: the longest key-down %d ms\n", air_longest_ms());
    CHECK(air_longest_ms() < 9000);
    CHECK(!host_text_has(PASS));

    wl_modem.close();
    for (int i = 0; i < 20 && ardop_busy(); i++)
        air_radio_tick(heard, heard);
    CHECK(!ardop_busy());
    close_page();
    wl_password_forget();
}

/* nobody answers: ten calls, then said, and the ID */
static void nobody(void)
{
    uint32_t ms;

    air_radio_init("N0CALL");
    open_page();
    CHECK_EQ(wl_modem.open(), 0);
    wl_password_set(PASS);
    gate_start(0);
    gate_deaf = 1;
    CHECK_EQ(mail_run(0, &ms), WLX_FAILED);
    gate_deaf = 0;
    CHECK_STR(now_st().line, "ARDOP: no answer");
    CHECK_EQ(a_now().frames_sent, 10);
    CHECK(ms > 30000 && ms < 60000);
    gate_end();
    wl_modem.close();
    for (int i = 0; i < 20 && ardop_busy(); i++)
        air_radio_tick(heard, heard);
    close_page();
}

/* CONNECT with somebody on the frequency; @quiet_at ms: he stops then;
 * @anyway_at: CALL ANYWAY then. The frames of ours that went out while he
 * was there, and how long until the first one in *@first (0 none) */
static int over_him(int who, int quiet_at, int anyway_at, uint32_t *first)
{
    uint32_t t0;
    int over = 0;

    air_radio_init("N0CALL");
    open_page();
    CHECK_EQ(wl_modem.open(), 0);
    wl_password_set(PASS);
    gate_start(0);
    gate_deaf = 1;
    other = who;
    for (int i = 0; i < 200; i++)       /* there when the page opened, and for 2 s: then CONNECT */
        tick();
    air_touch();
    CHECK_EQ(wl_modem.connect("K1ABC-10"), 0);
    disc_sent = 0;
    CHECK_EQ(wl_ask_connect(WL_ROUTE_MODEM, "K1ABC-10"), 0);
    t0 = host_rtos_ticks;
    *first = 0;
    while (now_st().job == WLJ_CONNECT && host_rtos_ticks - t0 < 120000u) {
        uint32_t t = host_rtos_ticks - t0;
        int was = a_now().frames_sent;

        if (quiet_at && t >= (uint32_t)quiet_at)
            other = ALONE;
        if (anyway_at && t >= (uint32_t)anyway_at) {
            anyway_at = 0;
            air_touch();
            CHECK(wl_modem.may_anyway && wl_modem.may_anyway());
            if (wl_modem.anyway)
                wl_modem.anyway();
        }
        tick();
        if (a_now().frames_sent > was) {
            *first = *first ? *first : t;
            over += other != ALONE;
        }
        if (*first && t > *first + 6000 && (quiet_at || a_now().frames_sent >= 2))
            break;                      /* seen: enough of it */
    }
    printf("wl_air: with him there: [%s], %d frames over him, the first after %u ms\n", now_st().line, over, (unsigned)*first);
    other = ALONE;
    if (now_st().job == WLJ_CONNECT) {
        wl_ask_stop();
        wl_modem.disconnect();
    }
    for (int i = 0; i < 3000 && (a_now().state != ARDOP_IDLE || now_st().job == WLJ_CONNECT); i++)
        tick();
    CHECK_EQ(a_now().state, ARDOP_IDLE);
    CHECK(!air_keyed());
    CHECK(!air_session_limit());
    gate_deaf = 0;
    gate_end();
    return over;
}

static void him_closed(void)
{
    wl_modem.close();
    for (int i = 0; i < 20 && ardop_busy(); i++)
        air_radio_tick(heard, heard);
    CHECK(!ardop_busy());
    close_page();
}

static void somebody(void)
{
    uint32_t first;

    /* he talks on: never called, and said why */
    CHECK_EQ(over_him(TALKING, 0, 0, &first), 0);
    CHECK_EQ(first, 0);
    CHECK_STR(now_st().line, "ARDOP: not called, the frequency is in use");
    CHECK_EQ(a_now().frames_sent, 0);
    CHECK_EQ(a_now().id_state, 0);      /* nothing went out: nothing to identify */
    him_closed();
    /* a carrier that never moves, there since before the page opened */
    CHECK_EQ(over_him(WHISTLING, 0, 0, &first), 0);
    CHECK_EQ(a_now().frames_sent, 0);
    him_closed();
    /* he stops after 8 s: called, once it was quiet long enough */
    CHECK_EQ(over_him(TALKING, 8000, 0, &first), 0);
    CHECK(first >= 9000 && first <= 11500);
    him_closed();
    /* CALL ANYWAY, its repeats too */
    CHECK(over_him(TALKING, 0, 5000, &first) >= 2);
    CHECK(first >= 5000 && first <= 5100);
    him_closed();
    wl_password_forget();
}

int main(void)
{
    signal(SIGPIPE, SIG_IGN);
    air();
    nobody();
    somebody();
    return check_done("test_wl_air");
}
