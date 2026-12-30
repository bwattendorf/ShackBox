/* MeshCore through a LoRa board of the operator's own (ShackBox library,
 * crates/shackbox-ffi/src/mesh_if.rs, crates/meshcore; docs/MESHCORE.md).
 *
 * The caller owns the TCP socket to the board and moves the bytes:
 *
 *   sbx_mesh_work_init(mem, size);
 *   sbx_mesh_connected(mem, now_ms, unix);     // the socket is open
 *   often:  n = sbx_mesh_poll(mem, now_ms, out, sizeof out);  write all n
 *           sbx_mesh_received(mem, now_ms, buf, got);
 *           sbx_mesh_status(mem, &s);  s.link NO_ANSWER, NOT_MESHCORE: close it
 *   sbx_mesh_closed(mem);                      // the socket is gone
 *
 * Text goes out only by sbx_mesh_send, once, never again by itself. One
 * task; the texts are UTF-8 without control characters, NUL-ended.
 * Nothing here keys the radio. */
#ifndef SHACKBOX_MESH_H
#define SHACKBOX_MESH_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_MESH_DIRECT 0xFF            /* channel: none, a direct message (key) */
#define SBX_MESH_OUT 179                /* the most sbx_mesh_poll gives */
#define SBX_MESH_TEXT_MAX 133           /* the longest text sent, bytes */
#define SBX_MESH_MESSAGES 50            /* kept */

enum { SBX_MESH_OFF, SBX_MESH_STARTING, SBX_MESH_READY, SBX_MESH_NO_ANSWER, SBX_MESH_NOT_MESHCORE };
enum {
    SBX_MESH_SEND_NONE,
    SBX_MESH_SEND_QUEUED,
    SBX_MESH_SEND_SENT,                 /* the board has it (a channel's is never confirmed) */
    SBX_MESH_SEND_CONFIRMED,            /* the other node has it */
    SBX_MESH_SEND_REFUSED,              /* by the board, send_err its code */
    SBX_MESH_SEND_UNSURE                /* the link broke first: sent or not, not known */
};
enum { SBX_MESH_PERSON = 1, SBX_MESH_REPEATER, SBX_MESH_ROOM, SBX_MESH_SENSOR };

struct sbx_mesh_status {
    uint8_t link, send, send_err;
    uint8_t channels;                   /* the board's places for them, used or not */
    uint16_t nodes, messages;
    uint32_t khz;                       /* the board's LoRa frequency */
    uint32_t changes;                   /* moves on with every change */
    char name[36];                      /* the board's */
};
struct sbx_mesh_message {
    uint8_t mine;                       /* sent from here */
    uint8_t channel;                    /* or SBX_MESH_DIRECT: with @key */
    uint8_t has_snr;
    int8_t snr4;                        /* dB x 4 */
    uint8_t key[6];
    uint8_t zero[2];                    /* no padding: these are compared whole */
    uint32_t time;                      /* Unix, by the sender's clock */
    char text[168];
};
struct sbx_mesh_node {
    uint8_t key[6];
    uint8_t kind;                       /* SBX_MESH_PERSON .. SENSOR */
    uint8_t has_pos;
    uint32_t advert;                    /* Unix, its last advert by its own clock */
    int32_t lat_e6, lon_e6;
    char name[36];
};

uint32_t sbx_mesh_work_size(void);
int sbx_mesh_work_init(void *work, uint32_t size);      /* 0; -1 NULL, -2 too small */
void sbx_mesh_work_done(void *work);
/* @unix 0: not known (the board's clock is left alone) */
void sbx_mesh_connected(void *work, uint32_t now_ms, uint32_t unix_s);
void sbx_mesh_closed(void *work);
int sbx_mesh_poll(void *work, uint32_t now_ms, uint8_t *out, int cap);      /* bytes to send, 0 none, -1 */
void sbx_mesh_received(void *work, uint32_t now_ms, const uint8_t *data, int n);
int sbx_mesh_status(void *work, struct sbx_mesh_status *out);
int sbx_mesh_channel(void *work, int i, char name[33]);                     /* 0, -1; "" not used */
int sbx_mesh_node(void *work, int i, struct sbx_mesh_node *out);            /* the one heard last first */
int sbx_mesh_message(void *work, int i, struct sbx_mesh_message *out);      /* the newest first */
int sbx_mesh_restore(void *work, const struct sbx_mesh_message *m);         /* the oldest first */
void sbx_mesh_clear(void *work);                                            /* the messages */
/* 1 taken; 0 not: not ready, one still under way, empty, too long, no such
 * channel or node, no time; -1 a bad argument */
int sbx_mesh_send(void *work, uint8_t channel, const uint8_t key[6], const char *text, int n, uint32_t unix_s);

#ifdef __cplusplus
}
#endif
#endif
