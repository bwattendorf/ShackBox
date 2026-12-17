/* Field Day networked logging for ShackBox (shackbox-modes, crates/fdnet
 * and crates/shackbox-ffi/src/fdnet_if.rs).
 *
 * Every station in the tent keeps the same log, dupe list and score. Each
 * station is a node (1..255, set by the operators). Logging a contact or
 * striking one out gives a message to broadcast (UDP over Wi-Fi); every
 * few seconds broadcast sbx_fdnet_status; pass every message heard to
 * sbx_fdnet_receive, which may answer through the send callback. Messages
 * may be lost, repeated or reordered: missing entries are asked for again
 * from the STATUS messages. ARRL Field Day rules: a station once per band
 * per mode (phone, CW, digital); phone 1 point, CW and digital 2 (power
 * multiplier and bonuses: contest crate). Up to 1024 entries (about 42 kB
 * of static memory) and 16 nodes. Tested on the PC only (simulated lossy
 * networks of up to four nodes); no Wi-Fi code here.
 * Integers and pointers only; one task. */
#ifndef SHACKBOX_FDNET_H
#define SHACKBOX_FDNET_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_FDNET_MSG_MAX 88
#define SBX_FDNET_CW      0
#define SBX_FDNET_PHONE   1
#define SBX_FDNET_DIGITAL 2

struct sbx_fdnet_tally {
    uint32_t contacts, dupes, voided, points;   /* points before multiplier */
    uint32_t cw, phone, digital;                /* counting contacts */
    uint32_t entries, refused;                  /* held; lost to a full log */
};

struct sbx_fdnet_entry {
    int32_t node;
    uint32_t seq;
    int32_t kind;          /* 0 contact, 1 void */
    int32_t state;         /* contact: 1 counts, 0 dupe, -1 struck out */
    uint32_t time, khz;
    int32_t mode;
    char call[13], class_[5], section[5];
    int32_t void_node;     /* void: the entry struck out */
    uint32_t void_seq;
};

typedef void (*sbx_fdnet_send_fn)(void *ctx, const uint8_t *msg, int len);

int  sbx_fdnet_init(int node);   /* 0, or -2 */
/* Message length, or -1 full, -2 invalid, -4 out too small. */
int  sbx_fdnet_log(uint32_t time, uint32_t khz, int mode, const char *call, const char *class_,
                const char *section, uint8_t *out, int cap);
int  sbx_fdnet_void(int node, uint32_t seq, uint8_t *out, int cap);
int  sbx_fdnet_status(uint8_t *out, int cap);
void sbx_fdnet_receive(const uint8_t *msg, int len, sbx_fdnet_send_fn send, void *ctx);
int  sbx_fdnet_is_dupe(uint32_t khz, int mode, const char *call);   /* 1, 0, -2 */
void sbx_fdnet_tally(struct sbx_fdnet_tally *out);
int  sbx_fdnet_entry(int i, struct sbx_fdnet_entry *out);   /* 1 filled, 0 none */

#ifdef __cplusplus
}
#endif

#endif
