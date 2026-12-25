/* NET VOICE core (net_voice.c): the one list of voice networks, their
 * readiness, and the operator's saved rooms, apart from any screen, radio,
 * socket or card. Pure (no LVGL, no RTOS): tests/test_net_voice.c. The page
 * (app/net_voice_ui.c) feeds it live facts and draws what it returns; the
 * network engines are ShackBox's own (app/hotspot.c, app/nt.c): this adds
 * none of its own.
 *
 * Nothing here tunes, keys or reaches a network: it never asks tx_guard and
 * never opens a socket. TALK is Network Terminal's (nt.h), with its lock,
 * and this only reports its state. docs/NET_VOICE.md. */
#ifndef NET_VOICE_H
#define NET_VOICE_H

#include <stdint.h>

/* The voice networks the NET VOICE page lists. The first four are carried
 * by the hotspot/Network Terminal engine today (nv_net_hs); P25 and NXDN
 * have a tile and wait for the network side (cloud/b4-net-nxdn-p25), so the
 * build says which are ready (struct nv_caps); AllStar and EchoLink are
 * tiles only until their terms are settled (docs/ALLSTAR_TERMS.md,
 * docs/ECHOLINK_RESEARCH.md). */
enum nv_net {
    NV_DSTAR,           /* D-STAR, DExtra reflector (hotspot HSN_DEXTRA) */
    NV_DMR,             /* DMR, Homebrew (HSN_DMR); needs a DMR ID */
    NV_YSF,             /* YSF/FCS reflector (HSN_YSF) */
    NV_M17,             /* M17 reflector (HSN_M17) */
    NV_P25,             /* P25 reflector (HSN_P25): who is talking, no sound */
    NV_NXDN,            /* NXDN reflector (HSN_NXDN): the same */
    NV_ALLSTAR,         /* AllStar Link (not built: terms open) */
    NV_ECHOLINK,        /* EchoLink (not built: research first) */
    NV_N
};
#define NV_BIT(n) (1u << (unsigned)(n))
/* the networks the hotspot links */
#define NV_BUILT_HOTSPOT (NV_BIT(NV_DSTAR) | NV_BIT(NV_DMR) | NV_BIT(NV_YSF) | NV_BIT(NV_M17) | \
                          NV_BIT(NV_P25) | NV_BIT(NV_NXDN))

/* what the build can do, so a tile turns ready when its engine lands
 * without a change here */
struct nv_caps {
    uint32_t built;     /* NV_BIT()s that can link */
};

/* the live facts the page reads from the radio for a tile's readiness */
struct nv_inputs {
    uint8_t wifi_joined;        /* Wi-Fi on and with an address */
    uint8_t have_call;          /* SET > My Station has a callsign */
    uint8_t have_dmr_id;        /* a DMR ID is set (DMR needs it) */
};

/* why a network is not ready to pick a room on (a tile's state) */
enum nv_ready {
    NV_READY,           /* pick a room and link */
    NV_NEED_WIFI,       /* Wi-Fi off or not joined */
    NV_NEED_CALL,       /* no callsign in SET > My Station */
    NV_NEED_DMR_ID,     /* DMR: no DMR ID */
    NV_NOT_BUILT        /* no network side in this build yet */
};

int nv_net_count(void);                         /* NV_N */
const char *nv_net_name(int net);               /* "D-STAR", "DMR", ...; "?" out of range */
int nv_net_from_name(const char *s, int len);   /* a token to nv_net, -1 if none; case ignored */
int nv_net_is_built(const struct nv_caps *c, int net);  /* 1 if this build links it */
int nv_net_hs(int net);                         /* HSN_* (hs_core.h), -1 not a hotspot network */
int nv_net_has_sound(int net);                  /* 0: P25, NXDN: a call's IDs only (hs_net.c mon_in) */
int nv_net_needs_dmr_id(int net);               /* 1 for DMR */
enum nv_ready nv_ready_of(const struct nv_caps *c, const struct nv_inputs *in, int net);
const char *nv_ready_text(enum nv_ready r);     /* a plain-words line (English; the page shows a str_id) */

/* A saved room/destination: the network, a short label, the host (a name or
 * address; "" the network's default), and the room within it (a DExtra
 * module letter, a YSF room name, an M17 module, or a DMR talk group). */
#define NV_LABEL 20
#define NV_HOST  48             /* "host" or "host:port" */
#define NV_ROOM  16
struct nv_dest {
    uint8_t net;                /* nv_net */
    char label[NV_LABEL];
    char host[NV_HOST];
    char room[NV_ROOM];
};

/* The hotspot's settings (DV GW SETUP's) and a room, the one way between
 * them. The room: D-STAR "XRF012 B" (reflector, module; no module: A), DMR
 * and NXDN the talk group (DMR "9990P": a private call), M17 the module letter; YSF and P25 have none
 * (a YSF favorite's is a name to read). The host: D-STAR's may be empty
 * (the reflector's own); ":port" only where it is not the network's own.
 * nv_dest_of: what SETUP has now, @d->label left empty.
 * nv_dest_set: 0, or NV_BAD_*: then @s is as it was. */
struct settings;
enum { NV_BAD_NET = -1, NV_BAD_HOST = -2, NV_BAD_ROOM = -3 };
void nv_dest_of(const struct settings *s, struct nv_dest *d);
int nv_dest_set(struct settings *s, const struct nv_dest *d);

/* FAVORITES: the operator's own file on the card (NET VOICE's own, not a
 * setting), one line per room: "NET;LABEL;HOST;ROOM". A blank line or one
 * that starts with '#' is a comment; any other line that does not parse is
 * skipped and counted (never a crash). */
#define NV_FAV_MAX 32
struct nv_favs {
    int n;
    int bad;                    /* lines skipped as malformed */
    struct nv_dest v[NV_FAV_MAX];
};
void nv_favs_clear(struct nv_favs *f);
/* parse @text (@len bytes); returns the count kept (f->n), f->bad set */
int nv_favs_parse(struct nv_favs *f, const char *text, int len);
/* write the list back as lines into @out (@size); returns bytes written
 * (without the NUL), or -1 if it would not fit */
int nv_favs_write(const struct nv_favs *f, char *out, int size);
/* add @d (its net/host/room not already there); 0 added, 1 already in,
 * -1 full or bad net */
int nv_fav_add(struct nv_favs *f, const struct nv_dest *d);
/* drop row @i; 0 done, -1 out of range */
int nv_fav_remove(struct nv_favs *f, int i);
/* row @i of @net already a favorite? -1 none, else its index */
int nv_fav_find(const struct nv_favs *f, const struct nv_dest *d);

/* RECENT: the last rooms linked, newest first, kept in RAM only. Adding one
 * that is already there moves it to the front; the oldest falls off. */
#define NV_RECENT 6
struct nv_recent {
    int n;
    struct nv_dest v[NV_RECENT];
};
void nv_recent_clear(struct nv_recent *r);
void nv_recent_add(struct nv_recent *r, const struct nv_dest *d);

/* 1 if the two name the same room (net, host and room match; host and room
 * case-insensitive, trimmed by the parser already) */
int nv_dest_same(const struct nv_dest *a, const struct nv_dest *b);

#endif
