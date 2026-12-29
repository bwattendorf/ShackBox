/* EchoLink: signing in, the list, one contact: el_node.h. Nothing here keys
 * the transmitter. */
#include "el_node.h"
#include "lib.h"

enum { J_NONE, J_LOGIN, J_LIST, J_LOGOUT };
enum { W_NONE, W_SEARCH, W_CALL };

#define OPEN_MS   15000u                /* a directory server's connection and answer */
#define LIST_IDLE 15000u                /* nothing more of the list that long */
#define LINGER_MS 400u                  /* the sockets stay that long after a BYE */
#define SOCKET_MS 8000u

static const char *const servers[] = { "servers.echolink.org", "nasouth.echolink.org", "naeast.echolink.org",
                                       "backup.echolink.org" };
#define SERVERS (int)(sizeof servers / sizeof servers[0])

void el_node_init(struct el_node *n, const struct el_node_io *io)
{
    memset(n, 0, sizeof *n);
    n->io = *io;
}

void el_node_cfg(struct el_node *n, const struct el_cfg *c, const char *station)
{
    int same = !strcmp(n->cfg.pw, c->pw) && !strcmp(n->cfg.host, c->host) && n->cfg.port == c->port;
    char my[EL_CALL];

    if (!el_call(el_my_call(c, station), my))
        my[0] = 0;
    same = same && !strcmp(my, n->my);
    n->cfg = *c;
    memcpy(n->my, my, sizeof my);
    if (!same) {
        n->refused = 0;
        n->signed_in = 0;
        n->srv = 0;
    }
}

static void idle(struct el_node *n, int end)
{
    n->phase = ELP_IDLE;
    n->end = (uint8_t)end;
    n->want = W_NONE;
}

/* what the operator asked for came to nothing; a contact that is up stays */
static void failed(struct el_node *n, int end)
{
    int asked = n->want != W_NONE;

    n->want = W_NONE;
    if (n->calling)
        return;
    if (asked)
        idle(n, end);
}

/* ------------------------------------------------------------ the directory */

static void job_open(struct el_node *n, int job, uint32_t now)
{
    const char *h = n->cfg.host[0] ? n->cfg.host : servers[n->srv % SERVERS];

    n->job = (uint8_t)job;
    n->sent = 2;                        /* the connection is still to be had */
    n->n_reply = 0;
    n->t0 = n->read_at = now;
    if (!n->io.tcp_open(n->io.arg, h, n->cfg.port))
        n->sent = 0;
}

static void job_end(struct el_node *n)
{
    if (n->sent != 2)                   /* else it is somebody else's */
        n->io.tcp_close(n->io.arg);
    n->job = J_NONE;
}

/* this server is no good: the next, or none is */
static void job_failed(struct el_node *n, uint32_t now)
{
    int job = n->job;

    job_end(n);
    n->srv = (uint8_t)((n->srv + 1) % SERVERS);
    if (job == J_LOGOUT || (n->cfg.host[0] ? 1 : ++n->srv_n >= SERVERS)) {
        n->srv_n = 0;
        n->signed_in = 0;
        n->signed_at = now;             /* in a contact: again in 5 minutes */
        if (n->want == W_SEARCH)
            n->n_found = 0;
        failed(n, ELE_NO_DIR);
        return;
    }
    job_open(n, job, now);
}

static void list_start(struct el_node *n)
{
    sbx_el_list_start(n->what, n->want == W_CALL);
    n->n_found = 0;
    n->found_at = 0;
}

static int job_send(struct el_node *n)
{
    uint8_t b[SBX_EL_LOGIN];
    int k = 1, m = n->io.minutes(n->io.arg);

    if (n->job == J_LIST) {
        list_start(n);
        b[0] = 's';
    } else {
        k = sbx_el_login(b, sizeof b, n->my, n->cfg.pw, n->job == J_LOGOUT ? 2 : n->phase == ELP_UP, m / 60, m % 60,
                         n->cfg.place);
    }
    if (k > 0 && n->io.tcp_write(n->io.arg, b, k) != k)
        k = -1;
    memset(b, 0, sizeof b);             /* the password was in it */
    __asm__ volatile("" ::"r"(b) : "memory");
    return k;
}

static void dial(struct el_node *n, uint32_t ip, uint32_t now)
{
    n->want = W_NONE;
    if (n->io.udp_open(n->io.arg, ip)) {
        idle(n, ELE_NO_NET);
        return;
    }
    n->phase = ELP_CALL;
    n->calling = 1;
    n->started = 0;
    n->dial_at = n->used_at = now;
}

static void list_done(struct el_node *n, uint32_t now)
{
    int fault = sbx_el_list_fault();

    job_end(n);
    n->srv_n = 0;
    n->list_at = now;
    n->listed = 1;
    n->used_at = now;
    n->stations = sbx_el_list_stations();
    if (fault) {
        n->refused = fault == 2;
        n->signed_in = 0;
        failed(n, fault == 2 ? ELE_PASSWORD : ELE_LOGIN);
        return;
    }
    memcpy(n->found_for, n->what, sizeof n->found_for);
    n->found_at = now;
    n->finds++;
    if (n->want == W_CALL) {
        if (n->n_found)
            dial(n, n->found[0].ip, now);
        else
            failed(n, ELE_NOT_FOUND);
    } else {
        failed(n, ELE_LISTED);
    }
}

static void job_step(struct el_node *n, uint32_t now)
{
    uint8_t b[512];
    int st, k, r = 0;

    if (n->sent == 2) {                 /* something else had the one connection */
        if (now - n->t0 >= OPEN_MS) {
            job_failed(n, now);
            return;
        }
        job_open(n, n->job, n->t0);
        if (n->sent == 2)
            return;
        n->read_at = now;
    }
    st = n->io.tcp_state(n->io.arg);
    if (st < 0 || (!st && now - n->read_at >= OPEN_MS)) {
        job_failed(n, now);
        return;
    }
    if (!st)
        return;
    if (!n->sent) {
        if (job_send(n) < 0) {
            job_failed(n, now);
            return;
        }
        n->sent = 1;
        n->read_at = now;
    }
    for (int turn = 0; turn < 8 && (k = n->io.tcp_read(n->io.arg, b, sizeof b)) > 0; turn++) {
        n->read_at = now;
        if (n->job == J_LIST) {
            r = sbx_el_list_feed(b, (uint32_t)k, n->found, EL_FOUND, &n->n_found);
            if (r)
                break;
        } else {
            for (int i = 0; i < k && n->n_reply < 2; i++)
                n->reply[n->n_reply++] = b[i];
        }
        st = 1;                         /* more may wait behind it */
    }
    if (n->job == J_LIST) {
        if (r > 0)
            list_done(n, now);
        else if (r < 0 || st == 2 || now - n->read_at >= LIST_IDLE)
            job_failed(n, now);
        return;
    }
    if (n->n_reply == 2) {
        int ok = n->reply[0] == 'O' && n->reply[1] == 'K', job = n->job;

        job_end(n);
        n->srv_n = 0;
        n->signed_in = ok && job == J_LOGIN;
        n->signed_at = now;
        if (!ok && job == J_LOGIN)
            failed(n, ELE_LOGIN);
    } else if (st == 2 || now - n->read_at >= OPEN_MS) {
        job_failed(n, now);
    }
}

/* nothing under way: what comes next */
static void job_next(struct el_node *n, uint32_t now)
{
    if (n->want && n->refused) {
        failed(n, ELE_PASSWORD);
        return;
    }
    if (n->want) {
        if (!n->signed_in || now - n->signed_at >= EL_AGAIN_MS) {
            if (!n->calling)
                n->phase = ELP_SIGN_IN;
            job_open(n, J_LOGIN, now);
        } else if (!n->listed || now - n->list_at >= EL_LIST_MS) {
            if (!n->calling)
                n->phase = ELP_LIST;
            job_open(n, J_LIST, now);
        }
        return;
    }
    if (n->calling)
        n->used_at = now;
    if ((!n->signed_in && !n->calling) || n->refused)
        return;
    if (now - n->used_at >= EL_IDLE_MS)
        job_open(n, J_LOGOUT, now);
    else if (now - n->signed_at >= EL_AGAIN_MS)
        job_open(n, J_LOGIN, now);
}

/* ------------------------------------------------------------ a contact */

static void send_all(struct el_node *n)
{
    uint8_t b[SBX_EL_OUT];
    uint16_t port;
    int k;

    while ((k = sbx_el_take(b, sizeof b, &port)) > 0)
        n->io.udp_send(n->io.arg, port == SBX_EL_PORT_CONTROL, b, k);
}

static void contact_over(struct el_node *n, int end, uint32_t now)
{
    n->calling = 0;
    n->linger = 1;                      /* the BYE goes first */
    n->linger_at = now;
    n->used_at = now;
    if (n->want)                        /* the next one is asked for already */
        n->phase = ELP_LIST;
    else
        idle(n, end);
}

static void contact_step(struct el_node *n, uint32_t now)
{
    static const uint8_t ends[] = { ELE_NONE, ELE_BY_US, ELE_NO_ANSWER, ELE_REFUSED, ELE_BY_THEM, ELE_LOST };
    int talked;

    if (n->linger && now - n->linger_at >= LINGER_MS) {
        n->linger = 0;
        n->io.udp_close(n->io.arg);
    }
    if (!n->calling)
        return;
    if (!n->started) {
        if (n->io.udp_ready(n->io.arg)) {
            n->started = 1;
            sbx_el_start(n->my, n->cfg.name, now);
        } else if (now - n->dial_at >= SOCKET_MS) {
            contact_over(n, ELE_NO_NET, now);
            return;
        }
    }
    talked = n->s.talking;
    sbx_el_tick(now);
    send_all(n);
    sbx_el_status(&n->s);
    if (talked && !n->s.talking)        /* the library ended it: too long, no microphone, no contact */
        n->talk_why = n->s.why;
    if (!n->started)
        return;
    if (n->s.phase == SBX_EL_UP && n->phase == ELP_CALL) {
        n->phase = ELP_UP;
        n->up_at = now;
    } else if (n->s.phase == SBX_EL_IDLE) {
        contact_over(n, n->s.end < sizeof ends ? ends[n->s.end] : ELE_LOST, now);
    }
}

void el_node_disconnect(struct el_node *n, uint32_t now)
{
    n->want = W_NONE;
    if (n->job == J_LIST)
        job_end(n);
    if (n->calling) {
        if (n->started) {
            sbx_el_stop();
            send_all(n);
        }
        sbx_el_status(&n->s);
        contact_over(n, ELE_BY_US, now);
    } else if (n->phase != ELP_IDLE) {
        idle(n, ELE_BY_US);
    }
}

/* ------------------------------------------------------------ asked for */

static int ask(struct el_node *n, const char *what, int want, int wifi, uint32_t now)
{
    if (el_gate(&n->cfg, n->my, wifi) != EL_READY)
        return -1;
    if (n->job == J_LIST)               /* the one before */
        job_end(n);
    format(n->what, sizeof n->what, "%s", what);
    n->want = (uint8_t)want;
    n->end = ELE_NONE;
    n->used_at = now;
    if (!n->calling)
        n->phase = ELP_LIST;
    return 0;
}

int el_node_search(struct el_node *n, const char *what, int wifi, uint32_t now)
{
    return what[0] ? ask(n, what, W_SEARCH, wifi, now) : -1;
}

int el_node_connect(struct el_node *n, const char *to, int wifi, uint32_t now)
{
    char call[EL_CALL];

    if (!el_call(to, call) || !strcmp(call, n->my) || el_gate(&n->cfg, n->my, wifi) != EL_READY)
        return -1;
    el_node_disconnect(n, now);
    return ask(n, call, W_CALL, wifi, now);
}

/* the station to call is in the last list, and that is fresh */
static uint32_t known(const struct el_node *n, uint32_t now)
{
    if (!n->signed_in || !n->found_at || now - n->found_at >= EL_FRESH_MS)
        return 0;
    for (uint32_t i = 0; i < n->n_found; i++)
        if (!strcmp(n->found[i].call, n->what))
            return n->found[i].ip;
    return 0;
}

void el_node_tick(struct el_node *n, int wifi, uint32_t now)
{
    if (el_gate(&n->cfg, n->my, wifi) != EL_READY) {    /* turned off, or Wi-Fi went */
        if (n->job)
            job_end(n);
        if (n->calling || n->want)
            el_node_disconnect(n, now);
        if (n->end == ELE_BY_US && !wifi)
            n->end = ELE_NO_NET;
        n->signed_in = 0;
        contact_step(n, now);
        return;
    }
    contact_step(n, now);
    if (n->want == W_CALL && !n->linger && !n->job) {
        uint32_t ip = known(n, now);

        if (ip)
            dial(n, ip, now);
    }
    if (n->job)
        job_step(n, now);
    else if (!n->linger)
        job_next(n, now);
}

void el_node_rx(struct el_node *n, int control, const uint8_t *p, int len, uint32_t now)
{
    static int16_t pcm[SBX_EL_PACKET];  /* one task: off its stack */
    int k;

    if (!n->calling || !n->started || len <= 0)
        return;
    if (control) {
        sbx_el_control(p, (uint32_t)len, now);
        return;
    }
    k = sbx_el_sound(p, (uint32_t)len, now, pcm);
    if (k > 0)
        n->io.play(n->io.arg, pcm, k);
}

/* ------------------------------------------------------------ the talk */

int el_node_ptt(struct el_node *n, int down, int tx_on, int rf, uint32_t now)
{
    if (!down) {
        sbx_el_ptt(0, now);
        send_all(n);
        sbx_el_status(&n->s);
        return 0;
    }
    if (n->s.talking)
        return 1;
    n->talk_why = n->phase != ELP_UP ? ELT_NOT_UP : !tx_on ? ELT_TX_OFF : rf ? ELT_RF_BUSY : ELT_OK;
    if (n->talk_why)
        return 0;
    if (sbx_el_ptt(1, now))
        n->talk_at = now;
    sbx_el_status(&n->s);
    n->talk_why = n->s.why;
    return n->s.talking;
}

void el_node_talk_tick(struct el_node *n, int tx_on, int rf, uint32_t now)
{
    if (!n->s.talking)
        return;
    if (!tx_on || rf) {
        el_node_ptt(n, 0, tx_on, rf, now);
        n->talk_why = !tx_on ? ELT_TX_OFF : ELT_RF_BUSY;
    }
}

void el_node_voice(struct el_node *n, const int16_t *pcm, uint32_t now)
{
    if (!n->s.talking || n->phase != ELP_UP)
        return;
    sbx_el_voice(pcm, now);
    send_all(n);
}

/* ------------------------------------------------------------ in words */

#define WORDS(t, i) ((unsigned)(i) < sizeof t / sizeof t[0] ? t[i] : "?")

const char *el_phase_text(int phase)
{
    static const char *const t[ELP_N] = { "not in contact", "signing in", "reading the list of stations", "calling",
                                          "in contact" };
    return WORDS(t, phase);
}

const char *el_end_text(int end)
{
    static const char *const t[ELE_N] = {
        "", "ended", "no network", "no directory server answered", "the directory did not take your call sign",
        "wrong password", "that station is not on line", "no answer", "the station refused the call",
        "the station ended it", "the station went quiet", "the list was read",
    };
    return WORDS(t, end);
}

const char *el_talk_text(int why)
{
    static const char *const t[ELT_N] = {
        "not talking", "not in contact", "the other station is talking", "the talk was too long",
        "no sound from the microphone", "SET > Function > Transmit is OFF", "the radio is on the air",
    };
    return WORDS(t, why);
}
