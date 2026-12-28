/* AllStar Link, this radio as a node that calls out: see as_node.h */
#include "as_node.h"
#include "lib.h"
#include "shackbox_iax2.h"

#define DNS_PORT     53
#define DNS_AGAIN_MS 3000
#define DNS_TRIES    3
#define CALL_MS      20000              /* from the first packet to linked */
#define OPEN_MS      20000              /* a name looked up, a socket */
#define REG_WAIT_MS  60000              /* the first registration, at most, before the call */
#define PING_MS      20000
#define RTX_MS       1000               /* the wire's retransmission, */
#define RTX_N        8                  /* and how often: 8 s of silence is a lost link */
#define HEARD_MS     300
#define VOICE_OFF_MS 60                 /* the voice's own clock this far from the time: set again */

static int due(uint32_t now, uint32_t at)
{
    return (int32_t)(now - at) >= 0;
}

static void drain(struct as_node *n, uint32_t now)
{
    uint8_t b[AS_DNS_OUT + 208];
    int k;

    for (int i = 0; i < 8 && (k = sbx_iax2_drain(now, b, sizeof b)) > 0; i++)
        n->io.send(n->io.arg, b, k);
}

static void shut(struct as_node *n)
{
    if (n->opened)
        n->io.close(n->io.arg);
    n->opened = 0;
}

static void ended(struct as_node *n, int why)
{
    n->phase = ASP_IDLE;
    n->end = (uint8_t)why;
    if (n->talking)
        n->talk_why = AST_NOT_UP;
    n->talking = 0;
    shut(n);
}

void as_node_init(struct as_node *n, const struct as_node_io *io)
{
    memset(n, 0, sizeof *n);
    n->io = *io;
    as_cfg_default(&n->cfg);
}

void as_node_cfg(struct as_node *n, const struct as_cfg *c)
{
    if (c->node != n->cfg.node || strcmp(c->pw, n->cfg.pw) || strcmp(c->host, n->cfg.host) || c->port != n->cfg.port) {
        n->reg_ok = n->reg_fails = 0;   /* another login: asked again, whatever the last answer was */
        n->reg_at = 0;
    }
    n->cfg = *c;
}

static void lookup(struct as_node *n, uint32_t now)
{
    uint32_t dns = n->io.dns(n->io.arg);

    if (!dns) {
        ended(n, ASE_NO_NET);
        return;
    }
    shut(n);
    n->io.open(n->io.arg, "", dns, DNS_PORT);
    n->opened = 1;
    n->phase = ASP_LOOKUP;
    n->t0 = n->dns_at = now;
    n->dns_tries = 0;
    n->dns_id = (uint16_t)(now * 40503u ^ n->to ^ 0x5B58u);
}

int as_node_connect(struct as_node *n, uint32_t to, const struct as_live *live, uint32_t now)
{
    if (!as_may_connect(&n->cfg, live) || !to || to > AS_NODE_MAX || to == n->cfg.node)
        return -1;
    if (n->phase != ASP_IDLE)
        as_node_disconnect(n, now);
    n->to = to;
    n->end = ASE_NONE;
    n->talk_why = AST_OK;
    n->rx_frames = n->tx_frames = 0;
    n->message[0] = 0;
    n->t0 = now;
    n->want = 1;                        /* on line from now on: registered, and again as it runs out */
    if (n->reg_ok) {
        lookup(n, now);
    } else {
        n->phase = ASP_REGISTER;
        n->reg_at = now;
        n->reg_fails = 0;
    }
    return 0;
}

void as_node_disconnect(struct as_node *n, uint32_t now)
{
    static const char bye[] = AS_TEXT_DISCONNECT;

    if (n->phase == ASP_UP)
        sbx_iax2_send_text(now, (const uint8_t *)bye, sizeof bye - 1);
    if (n->phase == ASP_UP || n->phase == ASP_CALL) {
        sbx_iax2_hangup(now, (const uint8_t *)"", 0);
        drain(n, now);
    }
    n->want = 0;                        /* the registration is left to run out */
    ended(n, ASE_BY_US);
}

void as_node_reg(struct as_node *n, int ok, enum as_reg r, uint32_t refresh_s, uint32_t now)
{
    uint32_t w;

    n->reg_busy = 0;
    if (!ok)
        r = AS_REG_UNCLEAR;
    if (n->reg_fails < 200 && r != AS_REG_OK)
        n->reg_fails++;
    w = as_reg_wait(r, refresh_s, n->reg_fails);
    n->reg_at = now + w * 1000u;
    if (r == AS_REG_OK) {
        n->reg_ok = 1;
        n->reg_fails = 0;
        n->reg_since = now;
        if (n->phase == ASP_REGISTER)
            lookup(n, now);
        return;
    }
    if (r == AS_REG_UNCLEAR) {          /* the last good one may still stand; the first is tried again while there is time */
        if (n->phase == ASP_REGISTER && now - n->t0 >= REG_WAIT_MS)
            ended(n, ASE_REG_FAILED);
        return;
    }
    n->reg_ok = 0;
    n->want = 0;                        /* refused: never sent over and over */
    if (n->phase == ASP_REGISTER)
        ended(n, r == AS_REG_NOT_ALLOWED ? ASE_REG_NOT_ALLOWED : ASE_REG_REFUSED);
}

static void call(struct as_node *n, uint32_t now)
{
    char to[12], me[12];

    format(to, sizeof to, "%u", (unsigned)n->to);
    format(me, sizeof me, "%u", (unsigned)n->cfg.node);
    sbx_iax2_call_new(SBX_IAX2_ROLE_CALLER, AS_LOCAL_CALL, now, SBX_IAX2_FMT_ULAW, SBX_IAX2_FMT_ULAW, RTX_MS, RTX_N);
    if (sbx_iax2_new_call_from(now, (const uint8_t *)"radio", 5, (const uint8_t *)to, (uint32_t)strlen(to),
                               (const uint8_t *)me, (uint32_t)strlen(me))) {
        ended(n, ASE_NO_ANSWER);
        return;
    }
    n->phase = ASP_CALL;
    n->t0 = now;
}

/* the DNS answer: the other node's port, and its address or its name */
static void dns_rx(struct as_node *n, const uint8_t *p, int len, uint32_t now)
{
    int r = as_srv_read(p, len, n->to, n->dns_id, &n->srv);

    if (r == AS_DNS_BAD)
        return;                         /* not our answer */
    if (r == AS_DNS_NONE || (!n->srv.ip && !n->srv.name[0]) || !n->srv.port) {
        ended(n, ASE_NO_NODE);
        return;
    }
    shut(n);
    n->io.open(n->io.arg, n->srv.ip ? "" : n->srv.name, n->srv.ip, n->srv.port);
    n->opened = 1;
    call(n, now);
}

static void text_rx(struct as_node *n, const char *t, int len, uint32_t now)
{
    char reply[AS_TEXT_REPLY];
    enum as_text k = as_text_in(t, len, reply);

    if (reply[0])
        sbx_iax2_send_text(now, (const uint8_t *)reply, (uint32_t)strlen(reply));
    if (k == AS_TXT_DISCONNECT) {
        sbx_iax2_hangup(now, (const uint8_t *)"", 0);
        drain(n, now);
        ended(n, ASE_BY_THEM);
    } else if (k == AS_TXT_MESSAGE) {
        int i = 0, sp = 0, o = 0;

        for (; i < len && t[i] && sp < 3; i++)          /* "M from to words" */
            sp += t[i] == ' ';
        for (; i < len && t[i] && o < (int)sizeof n->message - 1; i++)
            n->message[o++] = t[i] >= ' ' && t[i] <= '~' ? t[i] : ' ';
        n->message[o] = 0;
    }
}

void as_node_rx(struct as_node *n, const uint8_t *p, int len, uint32_t now)
{
    uint8_t m[320];
    int16_t pcm[AS_FRAME_SAMPLES];
    uint32_t mn = 0, rtt = 0;
    int r;

    if (len <= 0)
        return;
    if (n->phase == ASP_LOOKUP) {
        dns_rx(n, p, len, now);
        return;
    }
    if (n->phase != ASP_CALL && n->phase != ASP_UP)
        return;
    r = sbx_iax2_recv(p, (uint32_t)len, now, m, sizeof m, &mn, &rtt);
    switch (r) {
    case SBX_IAX2_ANSWERED:
        if (n->phase == ASP_CALL) {
            n->phase = ASP_UP;
            n->up_t0 = now;
            n->ping_at = now + PING_MS;
        }
        break;
    case SBX_IAX2_REJECTED:
        drain(n, now);
        ended(n, ASE_REFUSED);
        return;
    case SBX_IAX2_HUNGUP:
        drain(n, now);
        ended(n, n->phase == ASP_UP ? ASE_BY_THEM : ASE_REFUSED);
        return;
    case SBX_IAX2_VOICE:
        if (mn > sizeof m)
            mn = sizeof m;
        n->heard_at = now;
        n->rx_frames++;
        for (uint32_t i = 0; i < mn && !n->talking; i += AS_FRAME_SAMPLES) {   /* half duplex */
            uint32_t k = mn - i < AS_FRAME_SAMPLES ? mn - i : AS_FRAME_SAMPLES;

            if (sbx_iax2_ulaw_decode(m + i, k, pcm, AS_FRAME_SAMPLES) > 0)
                n->io.play(n->io.arg, pcm, (int)k);
        }
        break;
    case SBX_IAX2_TEXT:
        text_rx(n, (const char *)m, (int)(mn < sizeof m ? mn : sizeof m), now);
        break;
    }
    if (n->phase == ASP_CALL || n->phase == ASP_UP)
        drain(n, now);
}

void as_node_tick(struct as_node *n, const struct as_live *live, uint32_t now)
{
    if (n->phase != ASP_IDLE && !live->wifi_joined) {
        ended(n, ASE_NO_NET);
        n->reg_ok = 0;                  /* the address may be another one when it is back */
        n->reg_at = now;
        return;
    }
    /* the registration, and each one after it */
    if (n->want && !n->reg_busy && live->wifi_joined && due(now, n->reg_at) && as_may_connect(&n->cfg, live)) {
        if (!n->io.reg(n->io.arg))
            n->reg_busy = 1;
        else
            n->reg_at = now + 1000;     /* another page has the one HTTPS link */
    }
    switch (n->phase) {
    case ASP_REGISTER:
        if (now - n->t0 >= REG_WAIT_MS && !n->reg_busy)
            ended(n, ASE_REG_FAILED);
        break;
    case ASP_LOOKUP: {
        int s = n->io.ready(n->io.arg);

        if (now - n->t0 >= OPEN_MS) {
            ended(n, ASE_NO_NET);
        } else if (s > 0 && due(now, n->dns_at)) {
            uint8_t q[AS_DNS_OUT];
            int k = as_srv_query(n->to, n->dns_id, q, sizeof q);

            if (n->dns_tries++ >= DNS_TRIES || k < 0)
                ended(n, ASE_NO_NET);
            else
                n->io.send(n->io.arg, q, k);
            n->dns_at = now + DNS_AGAIN_MS;
        }
        break;
    }
    case ASP_CALL: {
        int s = n->io.ready(n->io.arg);

        if (s < 0) {
            ended(n, ASE_NO_NODE);
            break;
        }
        if (now - n->t0 >= CALL_MS || sbx_iax2_call_state() == SBX_IAX2_STATE_FAILED) {
            ended(n, ASE_NO_ANSWER);
            break;
        }
        if (s > 0)
            drain(n, now);
        break;
    }
    case ASP_UP:
        if (due(now, n->ping_at)) {
            sbx_iax2_ping(now);
            n->ping_at = now + PING_MS;
        }
        drain(n, now);
        if (sbx_iax2_call_state() == SBX_IAX2_STATE_FAILED)
            ended(n, ASE_LOST);
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------ talking */

int as_node_ptt(struct as_node *n, int down, int tx_on, int rf, uint32_t now)
{
    if (!down) {
        n->talking = 0;
        return 0;
    }
    if (n->talking)
        return 0;
    n->talk_why = n->phase != ASP_UP ? AST_NOT_UP : !tx_on ? AST_TX_OFF : rf ? AST_RF_BUSY : AST_OK;
    if (n->talk_why)
        return 0;
    n->talking = 1;
    n->talk_t0 = n->mic_at = n->voice_ts = now;
    return 1;
}

void as_node_talk_tick(struct as_node *n, int tx_on, int rf, uint32_t now)
{
    if (!n->talking)
        return;
    n->talk_why = n->phase != ASP_UP ? AST_NOT_UP : !tx_on ? AST_TX_OFF : rf ? AST_RF_BUSY :
                  now - n->talk_t0 >= AS_TALK_MAX_MS ? AST_TIMEOUT : now - n->mic_at >= AS_MIC_LOST_MS ? AST_NO_MIC : AST_OK;
    if (n->talk_why)
        n->talking = 0;
}

void as_node_voice(struct as_node *n, const int16_t *pcm, uint32_t now)
{
    uint8_t u[AS_FRAME_BYTES], b[AS_FRAME_BYTES + 16];
    int k;

    if (!n->talking || n->phase != ASP_UP)
        return;
    n->mic_at = now;
    if (now - n->voice_ts + VOICE_OFF_MS > 2 * VOICE_OFF_MS)    /* a gap, or a new talk */
        n->voice_ts = now;
    if (sbx_iax2_ulaw_encode(pcm, AS_FRAME_SAMPLES, u, sizeof u) == AS_FRAME_SAMPLES &&
        (k = sbx_iax2_send_voice(n->voice_ts, u, sizeof u, b, sizeof b)) > 0) {
        n->io.send(n->io.arg, b, k);
        n->tx_frames++;
    }
    n->voice_ts += AS_FRAME_MS;
}

int as_node_heard(const struct as_node *n, uint32_t now)
{
    return n->phase == ASP_UP && n->rx_frames && now - n->heard_at < HEARD_MS;
}

const char *as_phase_text(int p)
{
    static const char *const t[ASP_N] = { "not linked", "registering", "looking the node up", "calling", "linked" };

    return p >= 0 && p < ASP_N ? t[p] : "?";
}

const char *as_end_text(int e)
{
    static const char *const t[ASE_N] = {
        "", "ended here", "no network", "the node number or its password was refused",
        "this node number may not register", "the registration server did not answer", "that node is not on line",
        "no answer", "the other node refused the call", "the other node ended the link", "the link was lost",
    };

    return e >= 0 && e < ASE_N ? t[e] : "?";
}

const char *as_talk_text(int w)
{
    static const char *const t[AST_N] = { "", "not linked", "Transmit is OFF", "the radio is on the air",
                                          "time-out", "no microphone" };

    return w >= 0 && w < AST_N ? t[w] : "?";
}
