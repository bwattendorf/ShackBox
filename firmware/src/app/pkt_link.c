/* The packet link in the firmware: see pkt_link.h */
#include "FreeRTOS.h"
#include "task.h"
#include "bbs.h"
#include "bbs_cmd.h"
#include "gen_tx.h"
#include "gps.h"
#include "lib.h"
#include "log.h"
#include "modes.h"
#include "pkt_csma.h"
#include "pkt_link.h"
#include "radio.h"
#include "remote.h"
#include "settings.h"
#include "shackbox_aprs.h"
#include "shackbox_ax25.h"
#include "tx_guard.h"

#undef LOG_TAG
#define LOG_TAG "pkt"

#define CALL_MS   500                   /* the BBS call read again */
#define VOC_RATE  8000                  /* the FREQ mode's calls a second (LINK_TX_PER at 24 kHz) */
#define LOCAL_MS  600000                /* LOCAL left alone: ended (a game is kept), the BBS hears callers again */
#define PKT_USERS 8                     /* the BBS's last callers, for its U */
#define LINK_W    76                    /* a game's lines for a caller: an 80-column screen */
#define WAIT_MAX  (VOC_RATE / 2)        /* the voc task's wait for a next frame */

/* the aprs task's own */
static struct {
    uint8_t started;
    uint8_t kind;                       /* PKT_NONE, PKT_AUTO, PKT_HAND */
    uint8_t keyed;                      /* our transmission asked or on */
    uint8_t closing;
    uint8_t may_tx;                     /* frames may go now (the fast poll reads it) */
    int16_t why;
    uint32_t last_ms, frame_ms, key_ms, hold_until, close_at, call_at;
    uint32_t sent;
    uint32_t wait_ms;                   /* a frame waiting for a clear channel, so long */
    uint8_t wait_told;
    uint8_t params_due;                 /* frame and window for the link, when it is down */
    char bbs_call[BBS_CALL];            /* My Call with the BBS's SSID; "" none */
    char owner[BBS_CALL];
    char link_call[BBS_CALL];           /* what the link has */
    char peer[BBS_CALL];
    struct pkt_auto au;
    struct pkt_csma csma;
    struct bbs_cmd cmd;
    char out[PKT_OUT];                  /* the BBS's text waiting for the link */
    int out_n;
    uint8_t buf[PKT_PACLEN];
    int in_n, in_at;                    /* what came in buf, and how far the BBS took it */
    uint32_t local_ms;                  /* LOCAL's last line */
    int n_users;
    struct { char call[BBS_CALL]; int16_t utc_min; } user[PKT_USERS];    /* newest first */
} P;

/* the gui task's requests: each written, then its flag; the aprs task
 * takes it and clears the flag */
static volatile int8_t req_auto = -1;
static volatile uint8_t req_connect, req_line, req_bye, req_local;
static char req_peer[BBS_CALL];
static char req_text[PKT_LINE + 1];
static volatile uint8_t heard_peer;     /* pkt_link_frame: a frame from the peer */
/* AUTO's limits: set by the gui or the console, read by the aprs task
 * (req_cfg) and the card task (cfg_dirty), under taskENTER_CRITICAL */
static struct pkt_cfg cfg_want;
static uint8_t cfg_init, cfg_dirty;
static volatile uint8_t req_cfg;

/* the copy the gui reads (taskENTER_CRITICAL round the copies) */
static struct pkt_snap shown;
static volatile uint32_t shown_seq;

/* the voc task's handover: it sets wait (the modem its no longer), the
 * aprs task answers next: 1 a frame loaded, 2 none */
static volatile struct {
    uint8_t wait, next;
    uint16_t frames;
    uint32_t calls, waited;
} ch;

static uint32_t now_ms(void)
{
    return (uint32_t)xTaskGetTickCount();   /* a tick a millisecond (FreeRTOSConfig.h: 1000 Hz) */
}

/* ------------------------------------------------------------ the terminal */

static void term_add(const char *s)
{
    taskENTER_CRITICAL();
    if (shown.n_term == PKT_TERM_LINES) {
        memmove(shown.term[0], shown.term[1], sizeof shown.term[0] * (PKT_TERM_LINES - 1));
        shown.n_term--;
    }
    format(shown.term[shown.n_term++], PKT_TERM_W + 1, "%s", s);
    shown.term_seq++;
    shown.seq++;
    taskEXIT_CRITICAL();
}

/* received text: printable lines into the terminal, long ones broken
 * between words. @s 0: what waits for its line's end now */
static void term_text(const uint8_t *s, int n)
{
    static char line[PKT_TERM_SEE + 1];
    static int k;

    if (!s) {
        line[k] = 0;
        if (k)
            term_add(line);
        k = 0;
        return;
    }
    for (int i = 0; i < n; i++) {
        char c = (char)s[i];

        if (c == '\r' || c == '\n') {
            if (k || c == '\r') {
                line[k] = 0;
                term_add(line);
            }
            k = 0;
            continue;
        }
        if (c < ' ' || c > '~')
            continue;
        if (k == PKT_TERM_SEE) {
            int cut = c == ' ' ? k : 0;

            for (int j = k; j > PKT_TERM_SEE / 2 && !cut; j--)
                if (line[j - 1] == ' ')
                    cut = j;
            if (!cut)
                cut = k;
            line[k] = 0;
            {
                char keep = line[cut];

                line[cut] = 0;
                term_add(line);
                line[cut] = keep;
            }
            memmove(line, line + cut, (unsigned)(k - cut));
            k -= cut;
            if (!k && c == ' ')
                continue;
        }
        line[k++] = c;
    }
}

/* ------------------------------------------------------------ the voc task */

static void voc_start(void)
{
    ch.frames = 0;
    ch.calls = ch.waited = 0;
    ch.next = 0;
    __asm__ volatile("" ::: "memory");
    ch.wait = 1;                        /* the first frame from the aprs task */
}

static void voc_stop(void)
{
    ch.wait = 0;
    ch.next = 0;
}

static int voc_freq(int16_t mic, int16_t *out)
{
    int r;

    if (++ch.calls > (uint32_t)(PKT_ASK_S - 1) * VOC_RATE)
        return 0;                       /* its time up: let go */
    if (ch.wait) {
        for (int k = 0; k < LINK_TX_PER; k++)
            out[k] = 0;                 /* the carrier, no deviation */
        if (ch.next == 1) {
            ch.wait = 0;
            ch.next = 0;
            sbx_aprs_tx_start();        /* the frame loaded: out it goes */
        } else if (ch.next == 2 || ++ch.waited > WAIT_MAX) {
            return 0;                   /* nothing more: let go */
        } else {
            return 1;
        }
    }
    r = sbx_aprs_tx_sample(mic, out);
    if (!r) {                           /* a frame out */
        if (++ch.frames >= PKT_FRAMES_MAX)
            return 0;
        ch.next = 0;
        ch.waited = 0;
        __asm__ volatile("" ::: "memory");
        ch.wait = 1;                    /* the next from the aprs task */
    }
    return 1;
}

static const struct gen_tx_mode pkt_mode = {
    .name    = "packet",
    .kind    = GEN_TX_BBS,
    .src     = TXG_SRC_BBS,
    .carrier = GEN_TX_FREQ,
    .modes   = 1u << RADIO_FM,
    .ask_s   = PKT_ASK_S,
    .start   = voc_start,
    .stop    = voc_stop,
    .freq    = voc_freq,
};

/* ------------------------------------------------------------ the aprs task */

void pkt_link_fast(void)
{
    if (gen_tx_now() != &pkt_mode || !ch.wait || ch.next)
        return;
    if (!P.may_tx) {
        ch.next = 2;
        return;
    }
    sbx_aprs_set_deviation(PKT_DEV_HZ);
    sbx_aprs_set_txdelay(ch.frames ? PKT_TXDELAY_NEXT : PKT_TXDELAY);
    ch.next = sbx_aprs_tx_pending() ? 1 : 2;
}

void pkt_link_frame(const char *tnc2, int len)
{
    struct bbs_tnc2 t;

    P.frame_ms = now_ms();              /* the channel was busy */
    if (P.kind != PKT_NONE && !bbs_tnc2_split(tnc2, len, &t) &&
        bbs_call_same(t.src, (int)strlen(t.src), P.peer) && bbs_call_same(t.dst, (int)strlen(t.dst), P.link_call))
        heard_peer = 1;
}

static void out_put(const char *s, int n)
{
    if (n > PKT_OUT - P.out_n)
        n = PKT_OUT - P.out_n;          /* the rest dropped (the BBS's lists are shorter) */
    memcpy(P.out + P.out_n, s, (unsigned)n);
    P.out_n += n;
}

/* ------------------------------------------------------------ the BBS for a caller (bbs_cmd.h) */

static uint32_t io_seed(void)
{
    return xTaskGetTickCount() * 2654435761u ^ P.frame_ms;
}

static int io_users(int i, char *out, int size)
{
    char t[8];

    if (++i >= P.n_users)               /* the first is the one asking */
        return -1;
    bbs_utc_text(t, P.user[i].utc_min);
    format(out, size, t[0] ? "%s %s UTC" : "%s", P.user[i].call, t);
    return 0;
}

static void io_talk(const char *line)
{
    char t[PKT_TERM_W + 1];

    format(t, sizeof t, "%s: ", P.peer);
    term_text((const uint8_t *)t, (int)strlen(t));
    term_text((const uint8_t *)line, (int)strlen(line));
    term_text(0, 0);
}

static const struct bbs_io bbsio = { bbs_job_ask, bbs_job_done, bbs_mem, bbs_mem_free, io_seed, bbs_heard_line, io_users,
                                  io_talk };

/* the BBS begins for P.peer */
static void bbs_begin(int width)
{
    char hello[256];
    int n = bbs_cmd_begin(&P.cmd, bbs_store(), P.peer, P.bbs_call[0] ? P.bbs_call : "LOCAL", P.owner, hello, sizeof hello);

    bbs_cmd_io(&P.cmd, &bbsio, width);
    P.out_n = P.in_n = P.in_at = 0;
    P.closing = 0;
    out_put(hello, n);
}

/* what came in P.buf to the BBS, a line at a time, while it takes one and
 * its answer has room; then what goes on by itself (a game, a file) */
static void bbs_turn(void)
{
    static char reply[BBS_CMD_ROOM];    /* this task's */

    while (P.in_at < P.in_n && !bbs_cmd_busy(&P.cmd) && PKT_OUT - P.out_n >= (int)sizeof reply) {
        int k = P.in_at;

        while (k < P.in_n && P.buf[k] != '\r' && P.buf[k] != '\n')
            k++;
        if (k < P.in_n)
            k++;
        out_put(reply, bbs_cmd_input(&P.cmd, (const char *)P.buf + P.in_at, k - P.in_at, reply, sizeof reply));
        P.in_at = k;
    }
    if (PKT_OUT - P.out_n >= (int)sizeof reply)
        out_put(reply, bbs_cmd_poll(&P.cmd, reply, sizeof reply));
}

static void user_add(const char *call)
{
    memmove(&P.user[1], &P.user[0], sizeof P.user[0] * (PKT_USERS - 1));
    format(P.user[0].call, sizeof P.user[0].call, "%s", call);
    P.user[0].utc_min = (int16_t)gps_utc_minutes();
    if (P.n_users < PKT_USERS)
        P.n_users++;
}

static void set_call(const char *call)
{
    if (strcmp(call, P.link_call) && !sbx_ax25_set_call(call))
        format(P.link_call, sizeof P.link_call, "%s", call);
}

static void end_session(int e)
{
    char t[48];

    format(t, sizeof t, "*** %s %s", P.peer, e == 11 ? "disconnected" : e == 12 ? "disconnected by them" :
           e == 13 ? "refused" : "timed out");
    term_add(t);
    LOGI("%s", t + 4);
    if (P.kind == PKT_AUTO) {
        pkt_auto_ended(&P.au, now_ms() / 1000);
        bbs_cmd_end(&P.cmd);            /* a game is kept (pkt_link_poll sees it done) */
    }
    if (P.kind == PKT_HAND && !pkt_auto_on(&P.au))
        gen_tx_disarm(GEN_TX_BBS);      /* the operator's connection over */
    P.kind = PKT_NONE;
    P.closing = 0;
    P.out_n = 0;
    P.peer[0] = 0;
}

static void events(uint32_t now_s, int tx_on)
{
    int e;

    while ((e = sbx_ax25_poll_event())) {
        char t[48];

        if (e == 2) {                   /* a caller connected (the link listened) */
            sbx_ax25_peer(P.peer, sizeof P.peer);
            if (P.kind == PKT_NONE && pkt_auto_may_answer(&P.au, now_s, radio.hz, radio.mode, tx_on) == PKT_AUTO_YES &&
                bbs_store() && bbs_cmd_over(&P.cmd)) {
                P.kind = PKT_AUTO;
                pkt_auto_connected(&P.au, now_s);
                user_add(P.peer);
                bbs_begin(LINK_W);
                format(t, sizeof t, "*** %s connected (AUTO)", P.peer);
                term_add(t);
                LOGI("%s", t + 4);
            } else {
                sbx_ax25_disconnect();  /* not now after all */
            }
        } else if (e == 1) {            /* the operator's connection up */
            sbx_ax25_peer(P.peer, sizeof P.peer);
            format(t, sizeof t, "*** connected to %s", P.peer);
            term_add(t);
        } else if (e >= 11) {
            if (P.kind != PKT_NONE)
                end_session(e);
        }
    }
}

/* the BBS's call and owner from the settings, now and then */
static void calls(uint32_t now)
{
    struct settings s;
    char base[BBS_CALL];

    if (P.call_at && now - P.call_at < CALL_MS)
        return;
    P.call_at = now | 1;
    settings_get(&s);
    s.ft8_call[sizeof s.ft8_call - 1] = 0;
    if (bbs_call_make(s.ft8_call, bbs_ssid(&s), P.bbs_call))
        P.bbs_call[0] = 0;
    if (bbs_call_make(s.ft8_call, 0, base))
        base[0] = 0;
    memcpy(P.owner, base, sizeof P.owner);
}

void pkt_link_poll(void)
{
    uint32_t now = now_ms(), now_s = now / 1000, dt;
    int tx_on = tx_guard_enabled(), armed, why, state, busy;

    if (!P.started) {
        P.started = 1;
        P.last_ms = now;
        pkt_auto_init(&P.au);           /* AUTO OFF at every start */
        pkt_csma_init(&P.csma, PKT_PERSIST, PKT_SLOT_MS, now ^ 0x5EED);
        sbx_ax25_set_extended(0);
        P.params_due = 1;
        sbx_ax25_listen(0);
        set_call(PKT_DEAF_CALL);
    }
    dt = now - P.last_ms;
    P.last_ms = now;
    /* a frame still waiting for a clear channel: the link's own timers stand
       still, PKT_WAIT_MS at most, so its tries do not run out unsent (#238) */
    if (P.may_tx && !P.keyed && sbx_ax25_has_tx()) {
        P.wait_ms += dt;
        if (P.wait_ms > PKT_TELL_MS && !P.wait_told && P.kind == PKT_HAND) {
            P.wait_told = 1;
            term_add("*** waiting for a clear channel");
        }
    } else {
        P.wait_ms = 0;
    }
    if (!P.wait_ms || P.wait_ms > PKT_WAIT_MS)
        sbx_ax25_tick((int)(dt > 10000 ? 10000 : dt));
    calls(now);

    /* the gui's requests */
    if (req_cfg) {                      /* AUTO's limits from now on */
        struct pkt_cfg c;

        taskENTER_CRITICAL();
        c = cfg_want;
        req_cfg = 0;
        taskEXIT_CRITICAL();
        if (!pkt_auto_config(&P.au, &c))
            P.params_due = 1;
    }
    if (P.params_due && sbx_ax25_state() == 0) {
        sbx_ax25_set_params(P.au.cfg.v[PKT_CFG_WINDOW], P.au.cfg.v[PKT_CFG_PACLEN], PKT_N2, PKT_T1_MS, PKT_T3_MS);
        P.params_due = 0;
    }
    if (req_auto >= 0) {
        pkt_auto_set(&P.au, req_auto && P.bbs_call[0]);
        LOGI("AUTO %s", pkt_auto_on(&P.au) ? "ON" : "OFF");
        req_auto = -1;
    }
    armed = gen_tx_armed(GEN_TX_BBS);
    if ((!tx_on || !armed) && pkt_auto_on(&P.au)) {
        pkt_auto_set(&P.au, 0);         /* Transmit OFF, the lock, another mode armed: AUTO OFF */
        LOGI("AUTO OFF: %s", !tx_on ? "Transmit OFF" : "not armed");
    }
    state = sbx_ax25_state();
    if (req_connect) {
        if (P.kind == PKT_NONE && state == 0 && P.bbs_call[0] && tx_on && armed) {
            char t[48];

            set_call(P.bbs_call);
            if (!strcmp(P.link_call, P.bbs_call) && !sbx_ax25_connect(req_peer, 0)) {
                P.kind = PKT_HAND;
                P.wait_told = 0;
                format(P.peer, sizeof P.peer, "%s", req_peer);
                format(t, sizeof t, "*** connecting to %s", req_peer);
            } else {
                format(t, sizeof t, "*** %s: not connected", req_peer);
            }
            term_add(t);
        }
        req_connect = 0;
    }

    if (req_local) {                    /* the BBS on the TERM view: the link deaf meanwhile */
        if (P.kind == PKT_NONE && state == 0 && bbs_store() && bbs_cmd_over(&P.cmd)) {
            sbx_ax25_listen(0);
            set_call(PKT_DEAF_CALL);
            P.kind = PKT_LOCAL;
            P.local_ms = now_ms();
            format(P.peer, sizeof P.peer, "%s", P.owner[0] ? P.owner : "LOCAL");
            term_add("*** LOCAL: the BBS as a caller has it; nothing is sent");
            bbs_begin(PKT_TERM_SEE);
        }
        req_local = 0;
    }

    events(now_s, tx_on);
    state = sbx_ax25_state();
    why = pkt_auto_may_answer(&P.au, now_s, radio.hz, radio.mode, tx_on);
    P.why = (int16_t)why;

    /* the session */
    if (heard_peer) {
        heard_peer = 0;
        if (P.kind == PKT_AUTO)
            pkt_auto_heard(&P.au, now_s);
        tx_guard_auto_reply(TXG_SRC_BBS);   /* the far end answered */
    }
    if (P.kind == PKT_AUTO) {
        int c = pkt_auto_check(&P.au, now_s, radio.hz, radio.mode, tx_on && armed);

        do {
            if (P.in_at >= P.in_n) {
                P.in_at = 0;
                P.in_n = sbx_ax25_read(P.buf, sizeof P.buf);
                if (P.in_n > 0)
                    pkt_auto_heard(&P.au, now_s);
            }
            bbs_turn();
        } while (P.in_n > 0 && P.in_at >= P.in_n);
        if (req_line) {                 /* the operator talks to the caller */
            char t[PKT_LINE + 16];

            format(t, sizeof t, "\rOperator: %s\r", req_text);
            out_put(t, (int)strlen(t));
            term_add(t + 1);
            req_line = 0;
        }
        if (c != PKT_AUTO_YES && !P.closing) {
            char t[80];

            format(t, sizeof t, "\r*** BBS closing: %s\r", pkt_auto_text(c));
            P.out_n = 0;
            out_put(t, (int)strlen(t));
            P.closing = 1;
            P.close_at = now;
            if (c != PKT_AUTO_TOO_LONG && c != PKT_AUTO_IDLE)
                sbx_ax25_disconnect();  /* may not send: let it go (it times out) */
        }
        if (bbs_cmd_bye(&P.cmd) && !P.closing) {
            P.closing = 1;
            P.close_at = now;
        }
        if (P.closing && ((!P.out_n && sbx_ax25_idle()) || now - P.close_at > PKT_CLOSE_MS) && state == 2)
            sbx_ax25_disconnect();
    } else if (P.kind == PKT_HAND) {
        int n;

        while ((n = sbx_ax25_read(P.buf, sizeof P.buf)) > 0)
            term_text(P.buf, n);
        if (req_line) {
            if (state == 2) {
                char t[PKT_LINE + 3];

                format(t, sizeof t, "%s\r", req_text);
                out_put(t, (int)strlen(t));
                format(t, sizeof t, "> %s", req_text);
                term_add(t);
            }
            req_line = 0;
        }
        if (req_bye || !tx_on || !armed)
            sbx_ax25_disconnect();
    } else if (P.kind == PKT_LOCAL) {
        if (req_line && P.in_at >= P.in_n) {
            char t[PKT_LINE + 3];

            format(t, sizeof t, "> %s", req_text);
            term_add(t);
            P.in_n = format((char *)P.buf, sizeof P.buf, "%s\r", req_text);
            P.in_at = 0;
            P.local_ms = now_ms();
            req_line = 0;
        }
        bbs_turn();
        if (P.out_n) {
            term_text((const uint8_t *)P.out, P.out_n);
            P.out_n = 0;
        } else if (!bbs_cmd_busy(&P.cmd)) {
            term_text(0, 0);            /* a question without a line's end */
        }
        if (req_bye || bbs_cmd_bye(&P.cmd) || now_ms() - P.local_ms > LOCAL_MS) {
            bbs_cmd_end(&P.cmd);
            term_add("*** LOCAL ended");
            P.kind = PKT_NONE;
            P.peer[0] = 0;
        }
    } else if (!bbs_cmd_over(&P.cmd)) { /* a caller gone: the game being kept */
        static char t[BBS_CMD_ROOM];

        bbs_cmd_poll(&P.cmd, t, sizeof t);
    }
    req_bye = 0;
    if (P.out_n && state == 2) {        /* the text to the link, as it has room */
        int n = sbx_ax25_send((const uint8_t *)P.out, P.out_n);

        if (n > 0) {
            memmove(P.out, P.out + n, (unsigned)(P.out_n - n));
            P.out_n -= n;
        }
    }

    /* the link's call: the BBS's only while it may answer or the operator
       connects; else a call nobody has */
    state = sbx_ax25_state();
    if (state == 0 && P.kind == PKT_NONE) {
        int listen = why == PKT_AUTO_YES && armed && bbs_listening() && P.bbs_call[0] && bbs_cmd_over(&P.cmd);

        set_call(listen ? P.bbs_call : PKT_DEAF_CALL);
        sbx_ax25_listen(listen && !strcmp(P.link_call, P.bbs_call));
    }

    /* may frames go now? */
    if (P.kind == PKT_AUTO) {
        int c = pkt_auto_check(&P.au, now_s, radio.hz, radio.mode, tx_on && armed);

        P.may_tx = (c == PKT_AUTO_YES || c == PKT_AUTO_TOO_LONG || c == PKT_AUTO_IDLE) &&
                   pkt_auto_may_key(&P.au, now_s);
    } else if (P.kind == PKT_HAND) {
        P.may_tx = tx_on && armed;
    } else if (P.kind == PKT_LOCAL) {
        P.may_tx = 0;
    } else {
        P.may_tx = why == PKT_AUTO_YES && armed && !strcmp(P.link_call, P.bbs_call);
    }

    /* our transmission over: its time counted */
    if (P.keyed && gen_tx_now() != &pkt_mode) {
        P.keyed = 0;
        if (P.kind != PKT_HAND)
            pkt_auto_air(&P.au, now_s, now - P.key_ms);
        if (gen_tx_result() != GEN_TX_DONE)
            P.hold_until = (now + PKT_HOLD_MS) | 1;
    }
    /* channel access, then a start */
    busy = pkt_dcd(radio.channel_busy, 0, now - P.frame_ms) || radio_tx.on || gen_tx_now() ||
           (P.hold_until && (int32_t)(now - P.hold_until) < 0);
    /* the watchdog's one exception (tx_guard.h): AUTO ON, not the
       operator's own connection; said before each start */
    tx_guard_bbs_auto(pkt_auto_on(&P.au) && P.kind != PKT_HAND);
    if (!P.keyed && pkt_csma_poll(&P.csma, busy, P.may_tx && sbx_ax25_has_tx(), dt)) {
        int r = gen_tx_start(&pkt_mode, radio.hz, radio.mode);

        if (r == TXG_OK) {
            P.keyed = 1;
            P.key_ms = now;
            P.sent++;
            P.hold_until = 0;
        } else {
            P.hold_until = (now + PKT_HOLD_MS) | 1;
            LOGW("not sent: %s", gen_tx_why_text(r));    /* tx_guard's or gen_tx's own (tx3b) */
        }
    }

    /* the copy */
    taskENTER_CRITICAL();
    shown.auto_on = (uint8_t)pkt_auto_on(&P.au);
    shown.locked = (uint8_t)gen_tx_locked(GEN_TX_BBS);
    shown.kind = P.kind;
    shown.state = P.kind == PKT_LOCAL ? 2 : (uint8_t)sbx_ax25_state();
    shown.on_air = P.keyed;
    shown.why = P.why;
    memcpy(shown.call, P.link_call, sizeof shown.call);
    memcpy(shown.peer, P.peer, sizeof shown.peer);
    shown.air_ms = pkt_auto_air_ms(&P.au, now_s);
    shown.sent = P.sent;
    {
        int n = 0;

        for (int i = 0; i < P.au.n_conn && i < PKT_CFG_CONNS_MAX; i++)
            n += now_s - P.au.conn_at[i] < 3600u;
        shown.conns = (uint8_t)n;
        shown.conns_max = (uint8_t)P.au.cfg.v[PKT_CFG_CONNS];
        shown.air_max_s = P.au.cfg.v[PKT_CFG_AIR_S];
    }
    shown.seq++;
    shown_seq = shown.seq;
    taskEXIT_CRITICAL();
}

/* ------------------------------------------------------------ the gui task */

static void cfg_first(void)            /* under the critical section */
{
    if (!cfg_init) {
        pkt_cfg_defaults(&cfg_want);
        cfg_init = 1;
    }
}

int pkt_link_cfg_set(int i, long v)
{
    int r;

    taskENTER_CRITICAL();
    cfg_first();
    r = pkt_cfg_set(&cfg_want, i, v);
    if (!r) {
        cfg_dirty = 1;
        req_cfg = 1;
    }
    taskEXIT_CRITICAL();
    if (!r)
        LOGI("AUTO limit %s %ld", pkt_cfg_items[i].name, v);
    return r;
}

void pkt_link_cfg_get(struct pkt_cfg *out)
{
    taskENTER_CRITICAL();
    cfg_first();
    *out = cfg_want;
    taskEXIT_CRITICAL();
}

void pkt_link_cfg_loaded(const struct pkt_cfg *c)
{
    if (!c || !pkt_cfg_valid(c))
        return;
    taskENTER_CRITICAL();
    cfg_first();
    if (!cfg_dirty) {                   /* a change made before the card was read wins */
        cfg_want = *c;
        req_cfg = 1;
    }
    taskEXIT_CRITICAL();
}

int pkt_link_cfg_dirty(struct pkt_cfg *out)
{
    int r;

    taskENTER_CRITICAL();
    cfg_first();
    r = cfg_dirty;
    if (r) {
        *out = cfg_want;
        cfg_dirty = 0;
    }
    taskEXIT_CRITICAL();
    return r;
}

int pkt_link_auto(int on)
{
    int why;

    if (!on) {
        req_auto = 0;
        if (shown.kind != PKT_HAND)
            gen_tx_disarm(GEN_TX_BBS);
        return TXG_OK;
    }
    if (!tx_guard_enabled())
        return TXG_TX_OFF;              /* the master switch first */
    why = gen_tx_arm(GEN_TX_BBS);
    if (why != TXG_OK)
        return why;
    bbs_listen(1);                      /* the BBS hears: its monitor on */
    req_auto = 1;
    return TXG_OK;
}

int pkt_link_connect(const char *peer)
{
    char call[BBS_CALL];
    int why, n = 0;

    if (!tx_guard_enabled())
        return TXG_TX_OFF;
    if (!peer)
        return TXG_LOCKED;
    while (peer[n] == ' ')
        n++;
    if (bbs_call_make(peer + n, 0, call) || shown.kind != PKT_NONE || req_connect)
        return TXG_LOCKED;
    {
        const char *d = strchr(peer + n, '-');   /* its SSID kept */

        if (d && d[1]) {
            int ssid = 0;

            for (int k = 1; d[k]; k++) {
                if (d[k] < '0' || d[k] > '9' || (ssid = ssid * 10 + d[k] - '0') > 15)
                    return TXG_LOCKED;
            }
            if (bbs_call_make(peer + n, ssid, call))
                return TXG_LOCKED;
        }
    }
    why = gen_tx_arm(GEN_TX_BBS);
    if (why != TXG_OK)
        return why;
    bbs_listen(1);
    format(req_peer, sizeof req_peer, "%s", call);
    __asm__ volatile("" ::: "memory");
    req_connect = 1;
    return TXG_OK;
}

int pkt_link_local(void)
{
    if (!bbs_store() || shown.kind != PKT_NONE || shown.state || req_connect || req_local)
        return -1;
    req_local = 1;
    return 0;
}

int pkt_link_send(const char *line)
{
    if (!line || req_line || shown.kind == PKT_NONE)
        return -1;
    format(req_text, sizeof req_text, "%s", line);
    __asm__ volatile("" ::: "memory");
    req_line = 1;
    return 0;
}

void pkt_link_bye(void)
{
    req_bye = 1;
}

void pkt_link_snap(struct pkt_snap *out)
{
    taskENTER_CRITICAL();
    *out = shown;
    taskEXIT_CRITICAL();
    if (!out->seq)
        out->locked = (uint8_t)gen_tx_locked(GEN_TX_BBS);
}

uint32_t pkt_link_seq(void)
{
    return shown_seq;
}

/* ------------------------------------------------------------ the console */

int pkt_link_cmd(int argc, char **argv)
{
    struct pkt_cfg c;

    if (argc >= 1 && same_text(argv[0], "set")) {
        int i;
        long v = 0;
        const char *d;

        if (argc != 3 || (i = pkt_cfg_find(argv[1])) < 0)
            return CMD_USAGE;
        d = argv[2];
        if (!*d)
            return CMD_USAGE;
        for (; *d; d++) {
            if (*d < '0' || *d > '9' || v > 100000)
                return CMD_USAGE;
            v = v * 10 + (*d - '0');
        }
        if (!remote_local()) {
            say("bbs set: refused; the USB console only (not Wi-Fi or Bluetooth)\n");
        } else if (pkt_link_cfg_set(i, v)) {
            say("bbs set %s %ld: refused, outside %u..%u %s (nothing changed)\n", pkt_cfg_items[i].name, v,
                (unsigned)pkt_cfg_items[i].lo, (unsigned)pkt_cfg_items[i].hi, pkt_cfg_items[i].unit);
        }
    } else if (argc) {
        return CMD_USAGE;
    }
    pkt_link_cfg_get(&c);
    say("AUTO %s (OFF at every start; the BBS page's switch)\n", shown.auto_on ? "ON" : "OFF");
    for (int i = 0; i < PKT_CFG_N; i++)
        say("  %6s %4u %5s (%u..%u, default %u)\n", pkt_cfg_items[i].name, (unsigned)c.v[i],
            pkt_cfg_items[i].unit, (unsigned)pkt_cfg_items[i].lo, (unsigned)pkt_cfg_items[i].hi,
            (unsigned)pkt_cfg_items[i].def);
    return CMD_OK;
}
