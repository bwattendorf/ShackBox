/* EchoLink for ShackBox (crates/echolink, crates/shackbox-ffi/src/
 * echolink_if.rs): the operator's own microphone and loudspeaker to one
 * EchoLink station or conference. No sockets, no clock, no radio here: the
 * firmware (app/el_node.c) owns them. One task calls everything.
 *
 * It is never joined to another voice network (EchoLink's access policy,
 * item 4; docs/ECHOLINK_RESEARCH.md), and nothing here keys the radio.
 *
 * Integers and pointers only. */
#ifndef SHACKBOX_ECHOLINK_H
#define SHACKBOX_ECHOLINK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_EL_PORT_SOUND   5198        /* UDP */
#define SBX_EL_PORT_CONTROL 5199        /* UDP */
#define SBX_EL_PORT_DIR     5200        /* TCP: one request a connection */
#define SBX_EL_FRAME        160         /* samples of 8 kHz: 20 ms */
#define SBX_EL_PACKET       640         /* ... in a sound packet */
#define SBX_EL_OUT          304         /* the longest datagram */
#define SBX_EL_LOGIN        160         /* the longest sign-in record */

/* the directory: the record to sign in with (@shown: 0 on line, 1 busy,
 * 2 gone; @hh:@mm local). Its length, or -1. It holds the password as it
 * is, the directory's own way: wiped after it is sent, never logged. The
 * server answers "OK" even to a wrong password: the list tells. */
int sbx_el_login(uint8_t *out, uint32_t size, const char *call, const char *password, int shown, int hh, int mm,
                 const char *place);

/* the list of stations: ask with the one letter 's' */
struct sbx_el_entry {
    uint32_t ip;                        /* the first number in the highest byte */
    uint32_t node;
    char call[16];                      /* "-L" a link, "-R" a repeater, "*NAME*" a conference */
    char desc[28];
    uint8_t busy, rank, zero[2];
};
void sbx_el_list_start(const char *what, int exact);
/* its next bytes; the stations that fit in @out, the best first. 0 more to
 * come, 1 the end (or, exact, found), -1 not a list */
int sbx_el_list_feed(const uint8_t *p, uint32_t n, struct sbx_el_entry *out, uint32_t cap, uint32_t *have);
int sbx_el_list_fault(void);            /* 0 none, 1 not signed in, 2 a wrong password */
uint32_t sbx_el_list_stations(void);    /* read so far */

/* one contact */
enum { SBX_EL_IDLE, SBX_EL_CALLING, SBX_EL_UP };
enum { SBX_EL_END_NONE, SBX_EL_END_US, SBX_EL_END_NO_ANSWER, SBX_EL_END_REFUSED, SBX_EL_END_THEM, SBX_EL_END_LOST };
enum { SBX_EL_TALK_OK, SBX_EL_TALK_NOT_UP, SBX_EL_TALK_WAIT, SBX_EL_TALK_TOO_LONG, SBX_EL_TALK_NO_MIC };
void sbx_el_start(const char *call, const char *name, uint32_t now_ms);
void sbx_el_stop(void);
void sbx_el_control(const uint8_t *p, uint32_t n, uint32_t now_ms);
int sbx_el_sound(const uint8_t *p, uint32_t n, uint32_t now_ms, int16_t *pcm);  /* SBX_EL_PACKET samples, or 0 */
void sbx_el_tick(uint32_t now_ms);
int sbx_el_ptt(int down, uint32_t now_ms);      /* 1 a talk is on */
void sbx_el_voice(const int16_t *pcm, uint32_t now_ms);        /* SBX_EL_FRAME samples */
int sbx_el_chat(const char *line);
int sbx_el_take(uint8_t *out, uint32_t size, uint16_t *port);  /* what is to be sent: its length, 0 no more */

struct sbx_el_status {
    uint8_t phase, end, talking, why, hearing;
    uint8_t other_codec;                /* 1: sound came in a codec that is not built */
    uint8_t zero[2];
    uint32_t heard, sent, texts;        /* sound packets; texts counted */
    char who[16], name[32];
    char text[256];                     /* the last text from it, lines ended by \n */
};
void sbx_el_status(struct sbx_el_status *s);

#ifdef __cplusplus
}
#endif

#endif
