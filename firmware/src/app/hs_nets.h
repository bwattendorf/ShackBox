/* The hotspot's second and third networks (hs_nets.c): the NET lines of
 * \SHACKBOX\CONFIG\HOTSPOT.TXT, read into struct hs_xnet, and what makes a
 * set of networks impossible together. Pure: no OS, card, socket or
 * screen (tests/test_hs_nets.c). docs/HOTSPOT_AUTO.md, "Several networks".
 *
 * Network 1 is SETUP's NET, as it always was. A line for each other:
 *
 *     NET2=DMR,tgif.example.net,TG=31075,PREFIX=310
 *     NET3=YSF,ysf.example.net,42000
 *     NET1=PREFIX=91,DEFAULT
 *
 * NETn=NETWORK,SERVER[,PORT][,WORD...]: NETWORK DMR, YSF, M17, DEXTRA (or
 * D-STAR), P25, NXDN; SERVER a host, an IPv4 address or a name in
 * REFLECT.CSV (D-STAR: the reflector, "XRF012"); the words, any order:
 *     TG=91 or TG=9990P   DMR, NXDN: the talk group other modes' calls go to
 *     PREFIX=310          DMR: a handheld's talk groups that begin so go here
 *     MOD=C               M17, D-STAR: the module
 *     SLOT=1              DMR: the network's slot (else 2)
 *     HOST=...            D-STAR: the reflector's address
 *     DEFAULT             calls no rule places go here (else network 1)
 *     OPTIONS=...         DMR: the options, to the line's end (so the last)
 * NET1= takes only PREFIX and DEFAULT. Never a password here: a DMR
 * server's is its own DMR_PASSWORD@server= line, as before. A line that
 * does not read is not used, and says why (hs_xnet_why). A file without a
 * NET line is what it was. */
#ifndef HS_NETS_H
#define HS_NETS_H

#include "hs_multi.h"
#include "settings.h"

enum hs_xnet_bad {
    HSX_OK_LINE, HSX_BAD_NET, HSX_BAD_SERVER, HSX_BAD_PORT, HSX_BAD_TG, HSX_BAD_PREFIX, HSX_BAD_MOD,
    HSX_BAD_WORD, HSX_BAD_OPTIONS,
    /* together with another: */
    HSX_TWO_DEFAULTS, HSX_TWO_DSTAR, HSX_TWO_P25, HSX_TWO_NXDN, HSX_SAME_TG, HSX_SAME_SERVER,
    HSX_NO_LINE,        /* NETWORKS asks for it, no line for it */
    HSX_BAD_N
};

struct hs_xnet {
    uint8_t have;                       /* a line for it was read */
    uint8_t bad;                        /* HSX_*: why it is not used; 0 fine */
    uint8_t net;                        /* hs_core.h HSN_*; HSN_OFF for NET1 */
    uint8_t is_default;
    uint8_t slot;                       /* 1 or 2 */
    char mod;                           /* 'A'..'Z' */
    uint16_t port;                      /* 0: the network's own */
    uint32_t tg;                        /* as settings hsx_tg (HSX_TG_PRIVATE) */
    uint32_t prefix;
    char server[40];
    char host[40];                      /* D-STAR's HOST= */
    char opts[64];
};

/* the lines of @text (@n bytes) into out[0..2] (network 1..3); the last
 * line for a network wins. How many lines were there. */
int hs_nets_read(const char *text, int n, struct hs_xnet out[HS_LINK_N]);
const char *hs_xnet_why(int bad);
/* 1..3: how many networks SETUP's NETWORKS asks for (settings hsx_links) */
int hs_nets_count(const struct settings *s);
/* network @i's (1, 2) settings for the code that links one network: @s
 * (a copy of the radio's) with the line's in place of SETUP's NET fields.
 * SETUP's password is never given to another server. */
void hs_nets_settings(struct settings *s, const struct hs_xnet *x);
/* The @count networks together: @x (0: none read) with network 1 as @s
 * has it into @ls (linked 0), and each network's reason not to run into
 * bad[] (HSX_*; 0: it runs). Network 1 always runs. How many run. */
int hs_nets_links(const struct settings *s, const struct hs_xnet *x, int count, struct hs_links *ls,
                  uint8_t bad[HS_LINK_N]);

#endif
