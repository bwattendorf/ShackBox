/* AllStar Link, what is said besides IAX2 (as_link.c): the registration of
 * the operator's own node over HTTPS, the look-up of another node's address
 * in the DNS, and the short text messages two linked nodes send each other.
 * Text and bytes only: no socket, clock, card, screen or radio, nothing
 * connects from here (allstar.h's gate decides that, the glue does it).
 * Written from AllStarLink's published description of its registration
 * service, RFC 1035 (DNS), RFC 2782 (SRV) and our own tests against an
 * unchanged Asterisk seen from outside (docs/ALLSTAR.md); no app_rpt source
 * read. tests/test_as_link.c. */
#ifndef AS_LINK_H
#define AS_LINK_H

#include <stdint.h>
#include "allstar.h"

/* ---- registration: POST /v1/register, the answer always HTTP 200 */
#define AS_REG_HOST "register.allstarlink.org"  /* when the file names none */
#define AS_REG_OUT  640         /* the longest request */

/* the whole HTTPS request into @out. Its length, or -1: it does not fit,
 * no node or password, or a host with a character no host has. It holds
 * the password: never logged, wiped after it is sent. */
int as_reg_build(const struct as_cfg *c, char *out, int size);

enum as_reg {
    AS_REG_OK,          /* "N successfully registered" */
    AS_REG_BAD_LOGIN,   /* the node number or its password refused */
    AS_REG_NOT_ALLOWED, /* a private node number (below 2000) */
    AS_REG_UNCLEAR      /* no such message for our node: tried again later */
};
/* the answer's body (JSON) read for node @node; *@refresh_s: the seconds to
 * the next one as the server says, within AS_REFRESH_MIN..MAX */
#define AS_REFRESH_DEF 179
#define AS_REFRESH_MIN 60
#define AS_REFRESH_MAX 3600
enum as_reg as_reg_read(const char *body, int n, uint32_t node, uint32_t *refresh_s);
const char *as_reg_text(enum as_reg r);         /* a plain-words line (English) */
/* seconds to wait before the next try after @r, @fails the tries in a row
 * that did not work: the server's refresh when it did, else 30 s doubled
 * each time to 10 min. 0: not again until the operator changes something (a
 * refused password is not sent over and over). */
uint32_t as_reg_wait(enum as_reg r, uint32_t refresh_s, int fails);

/* ---- another node's address: the SRV record _iax._udp.N.nodes.allstarlink.org,
 * the port and a name, then that name's address */
#define AS_DNS_OUT 96
#define AS_DNS_NAME 80
int as_srv_query(uint32_t node, uint16_t id, uint8_t *out, int size);   /* its length, or -1 */
struct as_srv {
    uint16_t port;
    char name[AS_DNS_NAME];     /* where: "" none */
    uint32_t ip;                /* its address when the answer has it, host order; 0 to be asked */
};
enum { AS_DNS_OK = 0, AS_DNS_NONE = 1, AS_DNS_BAD = -1 };       /* found, no such node on line, not an answer to @id */
int as_srv_read(const uint8_t *p, int n, uint32_t node, uint16_t id, struct as_srv *s);

/* ---- the text messages of a link */
enum as_text {
    AS_TXT_OTHER,       /* not one we know: left alone */
    AS_TXT_KEYS,        /* the greeting: @reply goes back */
    AS_TXT_DISCONNECT,  /* the other side ends the link */
    AS_TXT_LINKS,       /* L: the nodes linked to it */
    AS_TXT_KEYED,       /* K, K?: who is keyed */
    AS_TXT_TELEMETRY,   /* T */
    AS_TXT_MESSAGE      /* M: words for people */
};
#define AS_TEXT_DISCONNECT "!!DISCONNECT!!"
#define AS_TEXT_REPLY 24
/* @t (@n bytes, a NUL at its end or not); @reply (AS_TEXT_REPLY bytes): what
 * to answer, "" nothing */
enum as_text as_text_in(const char *t, int n, char *reply);

#endif
