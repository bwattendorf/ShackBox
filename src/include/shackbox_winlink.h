/* Winlink mail over B2F: the session with a gateway (RMS), the message
 * format and the LZHUF compression. Rust in crates/winlink; this is its
 * C interface (src/winlink_if.rs).
 *
 * The session runs on a connected reliable byte link the caller owns
 * (ARDOP ARQ or AX.25). Each pass of the link's task:
 *   n = link_read(buf);       sbx_wl_rx(buf, n);
 *   n = sbx_wl_tx(buf, room); link_send(buf, n);
 *   sbx_wl_tick(ms, link_has_nothing_to_send);
 *   while ((k = sbx_wl_event(mid, &err))) ...;
 * When sbx_wl_state() is 6 (done) or 7 (failed) and the link has sent
 * everything, disconnect it. Nothing here keys a radio: the link does,
 * through the transmit switch, power cap, SWR trip and watchdog.
 *
 * The account password is asked for (store callback `password`) only
 * when the gateway challenges, used at once and cleared; it is never
 * kept or logged. One task only, never from an interrupt. No floats. */
#ifndef SHACKBOX_WINLINK_H
#define SHACKBOX_WINLINK_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* One waiting outgoing message (NUL-terminated text). */
struct sbx_wl_out_info {
    char mid[13];        /* message ID, 1..12 characters */
    uint32_t size;       /* uncompressed length */
    uint32_t csize;      /* compressed length (what is sent) */
    char title[81];      /* usually the subject, sent in the clear */
};

/* inbox_offer answers */
#define SBX_WL_ACCEPT 0
#define SBX_WL_REJECT 1  /* already have it */
#define SBX_WL_DEFER  2  /* not now */
#define SBX_WL_RESUME 3  /* send from *resume: bytes kept from a cut-off try */
/* outbox_result codes */
#define SBX_WL_SENT        0  /* delivered: remove it */
#define SBX_WL_ALREADY_HAD 1  /* the other side had it: remove it */
#define SBX_WL_DEFERRED    2  /* keep it for next time */

/* The mail store, usually files on the SD card. Messages are kept in
 * their compressed form (sbx_wl_compress). Every callback is required. */
struct sbx_wl_store_ops {
    void *ctx;
    int (*outbox_len)(void *ctx);
    /* message `index` (0-based) into *out; 1 if there is one */
    int (*outbox_info)(void *ctx, int index, struct sbx_wl_out_info *out);
    /* compressed bytes from `offset`; returns the count (short only at the end) */
    int (*outbox_read)(void *ctx, const char *mid, uint32_t offset, uint8_t *buf, int cap);
    void (*outbox_result)(void *ctx, const char *mid, int result);
    /* SBX_WL_ACCEPT/REJECT/DEFER, or SBX_WL_RESUME with *resume set */
    int (*inbox_offer)(void *ctx, const char *mid, uint32_t size, uint32_t csize, uint32_t *resume);
    /* store compressed bytes at `offset`; 1 ok */
    int (*inbox_write)(void *ctx, const char *mid, uint32_t offset, const uint8_t *data, int len);
    /* read back kept bytes (for a resume's CRC); returns the count */
    int (*inbox_read)(void *ctx, const char *mid, uint32_t offset, uint8_t *buf, int cap);
    /* ok 1: complete and checked; ok 0: damaged, throw its bytes away.
     * A message cut off by a lost link gets no call: keep it to resume. */
    void (*inbox_done)(void *ctx, const char *mid, int ok);
    /* lend the password of `call` into out; returns its length, 0 none */
    int (*password)(void *ctx, const char *call, char *out, int cap);
};

void sbx_wl_set_store(const struct sbx_wl_store_ops *ops);

#define SBX_WL_CLIENT  0
#define SBX_WL_GATEWAY 1
/* block: data bytes per block 1..250 (0: 125); timeout_ms 0: 300 s.
 * 0 ok, -1 bad argument. */
int sbx_wl_config(int role, const char *mycall, const char *target,
                  const char *locator, int block, uint32_t timeout_ms);
/* gateway role: up to 8 digits, different every session; "" none */
int sbx_wl_set_challenge(const char *challenge);
void sbx_wl_start(uint32_t now_ms);
void sbx_wl_rx(const uint8_t *data, int len);
int sbx_wl_tx(uint8_t *out, int cap);
void sbx_wl_tick(uint32_t now_ms, int link_idle);
void sbx_wl_link_lost(void);

/* 0 idle, 1 handshake, 2 waiting for answer, 3 sending, 4 waiting for
 * proposals, 5 receiving, 6 done, 7 failed */
int sbx_wl_state(void);

#define SBX_WL_E_TIMEOUT      1
#define SBX_WL_E_LINK_LOST    2
#define SBX_WL_E_NO_B2F       3
#define SBX_WL_E_LOGIN        4
#define SBX_WL_E_NO_PASSWORD  5
#define SBX_WL_E_REMOTE       6  /* see sbx_wl_error_text */
#define SBX_WL_E_PROP_SUM     7
#define SBX_WL_E_BAD_DATA     8
#define SBX_WL_E_STORE        9
#define SBX_WL_E_PROTOCOL    10
int sbx_wl_error(void);
int sbx_wl_error_text(char *out, int cap);

#define SBX_WL_EV_LOGGED_IN      1
#define SBX_WL_EV_SENT           2
#define SBX_WL_EV_ALREADY_HAD    3
#define SBX_WL_EV_DEFERRED       4
#define SBX_WL_EV_RECEIVED       5
#define SBX_WL_EV_RECEIVE_FAILED 6
#define SBX_WL_EV_DONE           7
#define SBX_WL_EV_FAILED         8
/* next event (0: none); mid: 13 bytes or NULL; err: for EV_FAILED.
 * The queue holds 16: read it every pass. */
int sbx_wl_event(char *mid, int *err);
void sbx_wl_progress(uint32_t *done, uint32_t *total);

/* Compression (one 20 KB work area, one call at a time). Negative:
 * -1 output too small, -2 cut short, -3 bad CRC, -4 corrupt, -5 too big */
int sbx_wl_compress(const uint8_t *in, int len, uint8_t *out, int cap);
int sbx_wl_decompress(const uint8_t *in, int len, uint8_t *out, int cap);
int sbx_wl_compressed_size(const uint8_t *in, int len);

/* Writing a message into buf, in this order: begin, to/cc, file
 * (declarations), body, file_data (each, in order), finish. Negative:
 * SBX_WL_M_* */
#define SBX_WL_M_FULL      -1
#define SBX_WL_M_MISSING   -2
#define SBX_WL_M_TOO_LONG  -3
#define SBX_WL_M_BAD_CHAR  -4
#define SBX_WL_M_ORDER     -5
#define SBX_WL_M_FILES     -6
#define SBX_WL_M_MALFORMED -7
void sbx_wl_make_mid(const uint8_t *seed, int len, char out[13]);
int sbx_wl_msg_begin(uint8_t *buf, int cap, const char *mid,
                     int year, int month, int day, int hour, int minute,
                     const char *from, const char *subject, const char *mbo);
int sbx_wl_msg_to(const char *addr);
int sbx_wl_msg_cc(const char *addr);
int sbx_wl_msg_file(const char *name, uint32_t size);
int sbx_wl_msg_body(const uint8_t *data, int len);
int sbx_wl_msg_file_data(const uint8_t *data, int len);
int sbx_wl_msg_finish(void);   /* the message length */

/* Reading a message (nothing kept between calls). */
int sbx_wl_read_check(const uint8_t *raw, int len);
int sbx_wl_read_header(const uint8_t *raw, int len, const char *name, int index,
                       char *out, int cap);
int sbx_wl_read_body(const uint8_t *raw, int len, int *offset);
int sbx_wl_read_file(const uint8_t *raw, int len, int index, char *name,
                     int name_cap, int *offset);


/* Winlink over the internet: a TCP connection to the CMS ("telnet"), a
 * two-line login (call sign, then the public access code CMSTelnet, not
 * the account password), then the same B2F session as over a radio
 * link. The account password is still only lent by the store's
 * `password` callback when the CMS's ;PQ: challenge asks for it.
 *   sbx_wl_set_store(&ops);
 *   sbx_wl_config(SBX_WL_CLIENT, mycall, SBX_WLCMS_TARGET, grid, 0, 0);
 *   connect to SBX_WLCMS_HOST:SBX_WLCMS_PORT, then sbx_wlcms_begin(NULL, ms);
 *   each pass: sbx_wlcms_rx(...), sbx_wlcms_tx(...), sbx_wlcms_tick(...),
 *   sbx_wl_event(...); close the socket at state 3 or 4 once tx is empty.
 * No radio is involved: nothing here or below keys a transmitter. */
#define SBX_WLCMS_HOST   "cms.winlink.org"
#define SBX_WLCMS_PORT   8772
#define SBX_WLCMS_TARGET "WL2K"
/* access_code NULL: the CMS's public one. 0, or -1 (no session configured,
 * or a bad code: 1..32 printable characters, no spaces). */
int  sbx_wlcms_begin(const char *access_code, uint32_t now_ms);
void sbx_wlcms_rx(const uint8_t *data, int len);
int  sbx_wlcms_tx(uint8_t *out, int cap);
void sbx_wlcms_tick(uint32_t now_ms, int link_idle);
void sbx_wlcms_link_lost(void);
/* 0 idle, 1 logging in, 2 mail session running (see sbx_wl_state),
 * 3 done, 4 failed (sbx_wlcms_login_error, else sbx_wl_error) */
int  sbx_wlcms_state(void);
#define SBX_WLCMS_E_TIMEOUT    1   /* no prompts within 30 s */
#define SBX_WLCMS_E_LINK_LOST  2
#define SBX_WLCMS_E_REFUSED    3   /* a *** line: sbx_wlcms_error_text */
#define SBX_WLCMS_E_BAD_CONFIG 4   /* the session is not a client */
int  sbx_wlcms_login_error(void);
int  sbx_wlcms_error_text(char *out, int cap);

#ifdef __cplusplus
}
#endif
#endif
