/* EchoLink, the operator's side (echolink.c): the card's file, and the gate
 * that keeps it off until they set it up. Pure: no screen, radio, socket,
 * clock or card; tests/test_echolink.c.
 *
 * EchoLink here is the radio's own microphone and loudspeaker to one
 * EchoLink station over Wi-Fi (el_node.h, el_run.h). Nothing goes on the
 * air, and it is never joined to another voice network: its access policy
 * forbids that (item 4; docs/ECHOLINK_RESEARCH.md, net_audio.h).
 *
 * OFF by default. The operator uses their own call sign, validated at
 * echolink.org, and their own password. */
#ifndef ECHOLINK_H
#define ECHOLINK_H

#include <stdint.h>

/* ---- the card file \SHACKBOX\CONFIG\ECHOLINK.TXT (sd_paths.h
 * ECHOLINK_FILE, SDF_ECHOLINK), key=value, one per line. The password is
 * masked on the screen, never logged, and no part of a bug report. */
#define EL_CALL     16
#define EL_NAME     24
#define EL_PLACE    28
#define EL_PW       32
#define EL_HOST     48
#define EL_PORT_DEF 5200
#define EL_FAVS     6

struct el_cfg {
    uint8_t  on;                /* ON=1: the operator turned it on */
    char     call[EL_CALL];     /* "" = SET > My Station's */
    char     name[EL_NAME];     /* shown to the other side */
    char     place[EL_PLACE];   /* shown in the list of stations */
    char     pw[EL_PW];         /* "" = unset */
    char     host[EL_HOST];     /* a directory server; "" = EchoLink's own (el_node.c) */
    uint16_t port;
    char     fav[EL_FAVS][EL_CALL];     /* FAV=W1AW-R: whom the operator calls, the last first */
    int      n_fav;
    int      bad;               /* lines not understood */
};

/* off, nothing set; its one favorite is EchoLink's own test server, which
 * plays back what it is told */
#define EL_ECHOTEST "*ECHOTEST*"
void el_cfg_default(struct el_cfg *c);
int el_cfg_parse(struct el_cfg *c, const char *text, int len);  /* c->bad */
/* the file's text; its length, or -1. @mask_pw: stars for the password */
int el_cfg_write(const struct el_cfg *c, char *out, int size, int mask_pw);
/* @s to a call sign as EchoLink has them (capitals, digits, - / * _) in
 * @out (EL_CALL bytes): 1, or 0 it is none */
int el_call(const char *s, char *out);
void el_fav_add(struct el_cfg *c, const char *call);    /* first; the last falls off a full list */
/* our call sign: the file's, else @station's (SET > My Station) */
const char *el_my_call(const struct el_cfg *c, const char *station);

enum el_block {
    EL_READY = 0,
    EL_OFF,                     /* not turned on */
    EL_NO_CALL,                 /* no call sign */
    EL_LINK_CALL,               /* one that ends in -L or -R: a link's or a repeater's, which this is not */
    EL_NO_PASSWORD,
    EL_NO_WIFI
};
enum el_block el_gate(const struct el_cfg *c, const char *station, int wifi);
const char *el_block_text(enum el_block b);     /* English, for the console */

#endif
