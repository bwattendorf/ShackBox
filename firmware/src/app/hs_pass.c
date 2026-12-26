/* Which server a DMR password is for: see hs_pass.h */
#include "lib.h"
#include "sha256.h"
#include "hs_core.h"
#include "hs_pass.h"

const char hs_pass_no_net[] = "no password for this network";
const char hs_pass_no_server[] = "no password for this server";
const char hs_pass_no_pass[] = "no DMR network password";
const char hs_pass_short[] = "the password has under 4 characters";

#define ANY_NET 0x7F                    /* hsx_host_net: set with NET at D-STAR, which has no SERVER: for any */

#define NOBODY  1u                      /* a fingerprint no server has */
#define UNSENT  1u                      /* the low bit of a server's: typed for it, not sent yet */

static int low(int c)
{
    return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c;
}

/* the port a login to @host goes to: DMR's own for 0, but a bare name's is
 * REFLECT.CSV's (refl_list.h refl_pick), 0 here */
static int real_port(const char *host, int port)
{
    return port || !strchr(host, '.') ? port : HS_DMR_PORT;
}

uint32_t hs_pass_server(const char *host, int port)
{
    char t[sizeof ((struct settings *)0)->hsx_host + 8];
    uint8_t h[32];
    unsigned n = 0;
    uint32_t v;

    port = real_port(host, port);
    for (; n < sizeof ((struct settings *)0)->hsx_host && host[n]; n++)
        t[n] = (char)low(host[n]);
    t[n++] = ':';                       /* (no host has one) */
    t[n++] = (char)(port >> 8 & 0xFF);
    t[n++] = (char)(port & 0xFF);
    sha256(t, n, h);
    v = ((uint32_t)h[0] << 24 | (uint32_t)h[1] << 16 | (uint32_t)h[2] << 8 | h[3]) & ~UNSENT;
    return v ? v : 2;
}

static void host_of(const struct settings *s, char *t)
{
    memcpy(t, s->hsx_host, sizeof s->hsx_host);
    t[sizeof s->hsx_host] = 0;
}

/* NET at a network that has a SERVER of its own kind, not DMR's */
static int other_net(int net)
{
    return net == HSN_YSF || net == HSN_M17 || net == HSN_P25 || net == HSN_NXDN;
}

static int same_host(const char *a, const char *b)
{
    while (*a && low(*a) == low(*b))
        a++, b++;
    return low(*a) == low(*b);
}

/* a file of before (hsx_host_net 0), about to change: SERVER was set for
 * the network it is on, and its passwords were used with that server, for
 * all we know. (HOTSPOT.TXT's is bound whether there is one now or not:
 * the card may not have been read. Without this the next server got it.) */
static void as_it_was(struct settings *s)
{
    char host[sizeof s->hsx_host + 1];

    if (s->hsx_host_net || !s->hsx_host[0])
        return;
    s->hsx_host_net = s->hsx_net == HSN_DMR || other_net(s->hsx_net) ? s->hsx_net : ANY_NET;
    host_of(s, host);
    if (!s->hsx_pass_srv && s->hsx_pass[0])
        s->hsx_pass_srv = other_net(s->hsx_net) ? NOBODY : hs_pass_server(host, s->hsx_port);
    /* (on YSF, M17, P25, NXDN the typed one is some DMR server's of before,
       nobody knows which: with this it must be typed again. HOTSPOT.TXT's
       names none: the first DMR server it is sent to, hs_pass_sending) */
    if (!s->hsx_card_srv && !other_net(s->hsx_net))
        s->hsx_card_srv = hs_pass_server(host, s->hsx_port);
}

void hs_pass_net_moving(struct settings *s)
{
    as_it_was(s);
}

void hs_pass_moving(struct settings *s, const char *to, int port, int net)
{
    char was[sizeof s->hsx_host + 1];
    int same;

    host_of(s, was);
    same = same_host(was, to);
    if (net != s->hsx_net || !same || real_port(to, port) != real_port(was, s->hsx_port))
        as_it_was(s);
    /* typed for this server and never sent: the same server's still, PORT
       typed after PASSWORD */
    if (same && s->hsx_pass_srv == (hs_pass_server(was, s->hsx_port) | UNSENT))
        s->hsx_pass_srv = hs_pass_server(to, port) | UNSENT;
    if (s->hsx_host_net || !was[0])
        s->hsx_host_net = net == HSN_DMR || other_net(net) ? (uint8_t)net : ANY_NET;
}

void hs_pass_typed(struct settings *s)
{
    char host[sizeof s->hsx_host + 1];

    host_of(s, host);
    s->hsx_pass_srv = s->hsx_pass[0] && host[0] ? hs_pass_server(host, s->hsx_port) | UNSENT : 0;
}

int hs_pass_sending(struct settings *s, uint32_t srv, int from, int *changed)
{
    uint32_t *to = from == PWF_CARD ? &s->hsx_card_srv : &s->hsx_pass_srv;

    *changed = 0;
    if (from != PWF_CARD && from != PWF_TYPED)
        return from == PWF_OWN;
    if (*to == srv)
        return 1;
    if (*to && *to != (srv | UNSENT))
        return 0;                       /* another's (typed anew since, for another) */
    *to = srv;
    *changed = 1;
    return 1;
}

static void take(struct hs_pass_got *g, const char *pass, int from, int bind)
{
    unsigned n = 0;

    for (; n < sizeof g->pass - 1 && pass[n]; n++)
        g->pass[n] = pass[n];
    if (n && n < HS_PASS_MIN) {
        memset(g->pass, 0, sizeof g->pass);
        g->why = hs_pass_short;
        return;
    }
    g->pass[n] = 0;
    g->from = (uint8_t)(n ? from : PWF_NONE);
    g->bind = (uint8_t)(n && bind);
    g->why = n ? "" : hs_pass_no_pass;
}

void hs_pass_pick(const struct settings *s, int link, const char *own, const char *card, struct hs_pass_got *g)
{
    char host[sizeof s->hsx_host + 1];
    int any;

    memset(g, 0, sizeof *g);
    if (own) {
        take(g, own, PWF_OWN, 0);
        return;
    }
    g->why = link ? hs_pass_no_net : hs_pass_no_pass;
    host_of(s, host);
    if (link || (!card && !s->hsx_pass[0]))
        return;
    g->srv = hs_pass_server(host, s->hsx_port);
    /* not bound: the present server's, unless SERVER was set for a YSF,
       M17, P25 or NXDN reflector */
    any = !other_net(s->hsx_host_net);
    if (card && (s->hsx_card_srv ? s->hsx_card_srv == g->srv : any))
        take(g, card, PWF_CARD, !s->hsx_card_srv);      /* "" one that could not be taken: not SETUP's instead */
    else if (s->hsx_pass[0] && (s->hsx_pass_srv ? (s->hsx_pass_srv & ~UNSENT) == g->srv : any)) {
        char t[sizeof s->hsx_pass + 1];

        memcpy(t, s->hsx_pass, sizeof s->hsx_pass);
        t[sizeof s->hsx_pass] = 0;
        take(g, t, PWF_TYPED, s->hsx_pass_srv != g->srv);
        memset(t, 0, sizeof t);
    } else {
        g->why = hs_pass_no_server;
    }
}
