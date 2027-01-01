/* The DMR Homebrew Repeater Protocol, client side: see hbp.h. */
#include "lib.h"
#include "sha256.h"
#include "hbp.h"

static void put32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint32_t get32(const uint8_t *p)
{
    return (uint32_t)p[0] << 24 | (uint32_t)p[1] << 16 | (uint32_t)p[2] << 8 | p[3];
}

static uint32_t get24(const uint8_t *p)
{
    return (uint32_t)p[0] << 16 | (uint32_t)p[1] << 8 | p[2];
}

static int tag_is(const uint8_t *p, int n, const char *tag)
{
    int k = (int)strlen(tag);

    return n >= k && !memcmp(p, tag, (unsigned)k);
}

int hbp_rptl(uint8_t out[HBP_RPTL_LEN], uint32_t id)
{
    memcpy(out, "RPTL", 4);
    put32(out + 4, id);
    return HBP_RPTL_LEN;
}

int hbp_rptk(uint8_t out[HBP_RPTK_LEN], uint32_t id, const uint8_t challenge[4], const char *pass)
{
    struct sha256 s;

    memcpy(out, "RPTK", 4);
    put32(out + 4, id);
    sha256_init(&s);
    sha256_add(&s, challenge, 4);
    sha256_add(&s, pass, strlen(pass));
    sha256_end(&s, out + 8);
    return HBP_RPTK_LEN;
}

int hbp_ping(uint8_t out[HBP_PING_LEN], uint32_t id)
{
    memcpy(out, "RPTPING", 7);
    put32(out + 7, id);
    return HBP_PING_LEN;
}

int hbp_rptcl(uint8_t out[HBP_RPTCL_LEN], uint32_t id)
{
    memcpy(out, "RPTCL", 5);
    put32(out + 5, id);
    return HBP_RPTCL_LEN;
}

int hbp_rpto(uint8_t *out, int size, uint32_t id, const char *opts)
{
    int n = (int)strlen(opts);

    if (n > HBP_OPTS_MAX || 8 + n > size)
        return -1;
    for (int i = 0; i < n; i++)
        if ((uint8_t)opts[i] < 0x20 || (uint8_t)opts[i] > 0x7E)
            return -1;
    memcpy(out, "RPTO", 4);
    put32(out + 4, id);
    memcpy(out + 8, opts, (unsigned)n);
    return 8 + n;
}

/* @len bytes at @p: @s (printable characters only, others as spaces),
 * space padded, cut */
static void field(uint8_t *p, int len, const char *s)
{
    int i = 0;

    for (; s && s[i] && i < len; i++)
        p[i] = (uint8_t)s[i] >= 0x20 && (uint8_t)s[i] <= 0x7E ? (uint8_t)s[i] : ' ';
    for (; i < len; i++)
        p[i] = ' ';
}

/* degrees x 10^6 as text with 4 decimals ("42.3601", "-71.0589") */
static void degrees(char *out, int size, int32_t e6)
{
    uint32_t a = e6 < 0 ? (uint32_t)-(int64_t)e6 : (uint32_t)e6;
    uint32_t q = (a + 50) / 100;                /* 10^-4 degrees, rounded */

    format(out, size, "%s%lu.%04lu", e6 < 0 ? "-" : "", (unsigned long)(q / 10000), (unsigned long)(q % 10000));
}

int hbp_rptc(uint8_t out[HBP_RPTC_LEN], uint32_t id, const struct hbp_config *c)
{
    char t[24];

    memcpy(out, "RPTC", 4);
    put32(out + 4, id);
    field(out + 8, 8, c->call);
    format(t, sizeof t, "%09lu", (unsigned long)(c->rx_hz % 1000000000u));
    field(out + 16, 9, t);
    format(t, sizeof t, "%09lu", (unsigned long)(c->tx_hz % 1000000000u));
    field(out + 25, 9, t);
    format(t, sizeof t, "%02u", (unsigned)(c->power_dbm > 99 ? 99 : c->power_dbm));
    field(out + 34, 2, t);
    format(t, sizeof t, "%02u", (unsigned)(c->cc >= 1 && c->cc <= 15 ? c->cc : 1));
    field(out + 36, 2, t);
    degrees(t, sizeof t, c->lat_e6);
    field(out + 38, 8, t);
    degrees(t, sizeof t, c->lon_e6);
    field(out + 46, 9, t);
    format(t, sizeof t, "%03u", (unsigned)(c->height_m > 999 ? 999 : c->height_m));
    field(out + 55, 3, t);
    field(out + 58, 20, c->location);
    field(out + 78, 19, c->description);
    field(out + 97, 1, "4");            /* simplex ([V]) */
    field(out + 98, 124, c->url);
    field(out + 222, 40, "ShackBox");
    field(out + 262, 40, "ShackBox hotspot");
    return HBP_RPTC_LEN;
}

int hbp_dmrd(uint8_t out[HBP_DMRD_LEN], const struct hbp_dmrd *d)
{
    memcpy(out, "DMRD", 4);
    out[4] = d->seq;
    out[5] = (uint8_t)(d->src >> 16);
    out[6] = (uint8_t)(d->src >> 8);
    out[7] = (uint8_t)d->src;
    out[8] = (uint8_t)(d->dst >> 16);
    out[9] = (uint8_t)(d->dst >> 8);
    out[10] = (uint8_t)d->dst;
    put32(out + 11, d->rptr);
    out[15] = (uint8_t)((d->slot == 2 ? 0x80 : 0) | (d->priv ? 0x40 : 0) | (d->frame_type & 3) << 4 |
                        (d->dtype & 15));
    put32(out + 16, d->stream);
    memcpy(out + 20, d->burst, 33);
    out[53] = 0;                        /* BER */
    out[54] = 0;                        /* RSSI */
    return HBP_DMRD_LEN;
}

enum hbp_kind hbp_parse(const uint8_t *p, int n, uint32_t id, uint32_t *value, struct hbp_dmrd *d)
{
    if (tag_is(p, n, "DMRD")) {
        if (n < HBP_DMRD_MIN || n > HBP_DMRD_LEN)
            return HBP_JUNK;
        memset(d, 0, sizeof *d);
        d->seq = p[4];
        d->src = get24(p + 5);
        d->dst = get24(p + 8);
        d->rptr = get32(p + 11);
        d->slot = p[15] & 0x80 ? 2 : 1;
        d->priv = p[15] & 0x40 ? 1 : 0;
        d->frame_type = p[15] >> 4 & 3;
        d->dtype = p[15] & 15;
        d->stream = get32(p + 16);
        d->burst = p + 20;
        if (d->frame_type == 3)
            return HBP_JUNK;            /* unused ([H]) */
        return HBP_DMRD;
    }
    if (tag_is(p, n, "RPTACK") || tag_is(p, n, "MSTACK")) {
        if (n == 10) {
            *value = get32(p + 6);
            return HBP_ACK;
        }
        if (n == 14 && get32(p + 6) == id) {    /* [H]: ID, then the challenge */
            *value = get32(p + 10);
            return HBP_ACK;
        }
        return HBP_JUNK;
    }
    if (tag_is(p, n, "MSTNAK")) {
        if (n == 6 || (n == 10 && get32(p + 6) == id))
            return HBP_NAK;
        return HBP_JUNK;
    }
    if (tag_is(p, n, "MSTPONG") || tag_is(p, n, "RPTPONG"))
        return n == 11 && get32(p + 7) == id ? HBP_PONG : HBP_JUNK;
    if (tag_is(p, n, "MSTCL"))
        return n == 9 && get32(p + 5) == id ? HBP_CLOSE : HBP_JUNK;
    return HBP_JUNK;
}

/* ------------------------------------------------------------ the link */

static void wipe(struct hbl *l)
{
    memset(l->pass, 0, sizeof l->pass);
    memset(l->challenge, 0, sizeof l->challenge);
    memset(l->pend, 0, sizeof l->pend);
    l->pend_n = 0;
}

void hbl_init(struct hbl *l)
{
    memset(l, 0, sizeof *l);
    l->why = "";
}

const char *hbl_state_name(int state)
{
    static const char *const n[] = { "off", "no network", "logging in", "password sent", "configuring",
                                     "options sent", "linked", "waiting" };

    return state >= 0 && state <= HBL_WAITING ? n[state] : "?";
}

static int same_cfg(const struct hbp_config *a, const struct hbp_config *b)
{
    return !strcmp(a->call, b->call) && a->rx_hz == b->rx_hz && a->tx_hz == b->tx_hz && a->cc == b->cc &&
           a->power_dbm == b->power_dbm;
}

void hbl_want(struct hbl *l, int want, uint32_t id, const char *pass, const char *opts,
              const struct hbp_config *cfg)
{
    int changed;

    want = want && id && pass && pass[0] && strlen(pass) <= HBP_PASS_MAX && cfg && cfg->call[0] &&
           (!opts || strlen(opts) <= HBP_OPTS_MAX);
    if (!want) {
        l->want = 0;
        wipe(l);
        return;
    }
    changed = id != l->id || strcmp(pass, l->pass) || strcmp(opts ? opts : "", l->opts) ||
              !same_cfg(cfg, &l->cfg);
    l->want = 1;
    if (!changed)
        return;
    if (l->state != HBL_OFF && l->state != HBL_NO_NET && l->state != HBL_WAITING)
        l->relog = 1;                   /* the next step closes, then logs in with these */
    l->id = id;
    memset(l->pass, 0, sizeof l->pass);
    memcpy(l->pass, pass, strlen(pass));
    format(l->opts, sizeof l->opts, "%s", opts ? opts : "");
    l->cfg = *cfg;
    l->cfg.call[sizeof l->cfg.call - 1] = 0;
    l->cfg.location = l->cfg.description = l->cfg.url = 0;      /* not kept: pointers */
}

const char hbl_why_id[] = "DMR ID refused: check it and ESSID";
const char hbl_why_pass[] = "password refused: check it and DMR ID";
const char hbl_why_config[] = "setup refused: check CC, FREQ, OPTIONS";
const char hbl_why_silent[] = "no answer: check SERVER and Internet";

static void fail(struct hbl *l, uint32_t now, const char *why, uint32_t wait)
{
    l->state = HBL_WAITING;
    l->why = why;
    if (!wait) {
        wait = l->backoff ? l->backoff * 2 : HBL_BACKOFF_MS;
        if (wait > HBL_BACKOFF_MAX)
            wait = HBL_BACKOFF_MAX;
        l->backoff = wait;
    }
    l->retry_at = now + wait;
    l->tries = 0;
    memset(l->challenge, 0, sizeof l->challenge);
}

static int login(struct hbl *l, uint32_t now, uint8_t *out)
{
    l->state = HBL_LOGIN;
    l->sent_at = now;
    l->tries++;
    return hbp_rptl(out, l->id);
}

int hbl_step(struct hbl *l, uint32_t now, int net, uint8_t *out)
{
    int logged = l->state != HBL_OFF && l->state != HBL_NO_NET && l->state != HBL_WAITING;

    if (!l->want || l->relog) {
        l->relog = 0;
        memset(l->pend, 0, sizeof l->pend);
        l->pend_n = 0;
        if (!logged) {
            if (!l->want)
                l->state = HBL_OFF;
            return 0;
        }
        l->state = l->want ? HBL_NO_NET : HBL_OFF;    /* wanted: logs in again at the next step */
        return hbp_rptcl(out, l->id);
    }
    if (l->pend_n > 0) {                /* the login's next packet */
        int n = l->pend_n;

        memcpy(out, l->pend, (unsigned)n);
        memset(l->pend, 0, sizeof l->pend);     /* RPTK's hash went through it */
        l->pend_n = 0;
        return n;
    }
    if (!net) {
        if (l->state != HBL_NO_NET && l->state != HBL_WAITING)
            l->state = HBL_NO_NET;
        return 0;
    }
    switch (l->state) {
    case HBL_OFF:
    case HBL_NO_NET:
        l->tries = 0;
        return login(l, now, out);
    case HBL_WAITING:
        if ((int32_t)(now - l->retry_at) < 0)
            return 0;
        l->tries = 0;
        return login(l, now, out);
    case HBL_LOGIN:
        if (now - l->sent_at < HBL_ANSWER_MS)
            return 0;
        if (l->tries >= HBL_TRIES) {
            fail(l, now, hbl_why_silent, 0);
            return 0;
        }
        return login(l, now, out);
    case HBL_AUTH:
    case HBL_CONFIG:
    case HBL_OPTIONS:
        if (now - l->sent_at >= HBL_ANSWER_MS)
            fail(l, now, "the master stopped answering", 0);
        return 0;
    case HBL_LINKED:
        if (now - l->heard_at >= HBL_SILENT_MS) {
            l->losses++;
            fail(l, now, "link lost (no pong)", 0);
            return 0;
        }
        if (now - l->sent_at >= HBL_PING_MS) {
            l->sent_at = now;
            l->pings++;
            return hbp_ping(out, l->id);
        }
        return 0;
    }
    return 0;
}

void hbl_heard(struct hbl *l, uint32_t now, enum hbp_kind k, uint32_t value)
{
    if (k == HBP_JUNK || l->state == HBL_OFF)
        return;
    l->heard_at = now;
    if (k == HBP_NAK) {
        l->naks++;
        if (l->state == HBL_LINKED) {   /* the master forgot us: log in again ([H]) */
            l->state = HBL_NO_NET;
            l->why = "the master asked for a new login";
        } else {
            fail(l, now, l->state == HBL_LOGIN ? hbl_why_id : l->state == HBL_AUTH ? hbl_why_pass : hbl_why_config,
                 HBL_NAK_MS);
        }
        return;
    }
    if (k == HBP_CLOSE) {
        fail(l, now, "the master closed the link", 0);
        return;
    }
    if (k != HBP_ACK)
        return;                         /* a pong or a DMRD: heard_at is all */
    switch (l->state) {
    case HBL_LOGIN:
        l->challenge[0] = (uint8_t)(value >> 24);
        l->challenge[1] = (uint8_t)(value >> 16);
        l->challenge[2] = (uint8_t)(value >> 8);
        l->challenge[3] = (uint8_t)value;
        l->pend_n = hbp_rptk(l->pend, l->id, l->challenge, l->pass);
        l->state = HBL_AUTH;
        break;
    case HBL_AUTH:
        l->pend_n = hbp_rptc(l->pend, l->id, &l->cfg);
        l->state = HBL_CONFIG;
        break;
    case HBL_CONFIG:
        if (l->opts[0] && (l->pend_n = hbp_rpto(l->pend, sizeof l->pend, l->id, l->opts)) > 0) {
            l->state = HBL_OPTIONS;
            break;
        }
        l->pend_n = 0;
        /* fall through - no options: linked */
    case HBL_OPTIONS:
        l->state = HBL_LINKED;
        l->logins++;
        l->backoff = 0;
        l->why = "";
        break;
    default:
        return;
    }
    l->sent_at = now;
}

int hbl_close_now(struct hbl *l, uint8_t out[HBP_RPTCL_LEN])
{
    int was = l->state;

    l->state = HBL_OFF;
    l->want = 0;
    l->relog = 0;
    wipe(l);
    if (was == HBL_OFF || was == HBL_NO_NET || was == HBL_WAITING)
        return 0;
    return hbp_rptcl(out, l->id);
}
