/* Stand-ins for shackbox-modes' Winlink and Winlink gateway list
 * (shackbox_winlink.h, shackbox_wlgw.h) in the simulator, and in the host
 * tests when the library's PC build is not there (test_wl_run's
 * WL_FAKE_LIB). Messages are made and read in Winlink's header form but
 * not compressed ("compressed" is a copy after a 2-byte mark); no session
 * ever logs in (the simulator has no network); no gateway list is ever
 * read. Nothing here sends anything anywhere. */
#include <stdint.h>
#include "lib.h"
#include "shackbox_winlink.h"
#include "shackbox_wlgw.h"

/* ---- the session: never gets anywhere */
void sbx_wl_set_store(const struct sbx_wl_store_ops *ops) { (void)ops; }
int sbx_wl_config(int role, const char *mycall, const char *target, const char *locator, int block,
                  uint32_t timeout_ms)
{
    (void)role, (void)target, (void)locator, (void)block, (void)timeout_ms;
    return mycall && *mycall ? 0 : -1;
}
int sbx_wl_set_challenge(const char *c) { (void)c; return 0; }
void sbx_wl_start(uint32_t now_ms) { (void)now_ms; }
void sbx_wl_rx(const uint8_t *d, int n) { (void)d, (void)n; }
int sbx_wl_tx(uint8_t *out, int cap) { (void)out, (void)cap; return 0; }
void sbx_wl_tick(uint32_t now_ms, int idle) { (void)now_ms, (void)idle; }
void sbx_wl_link_lost(void) {}
int sbx_wl_state(void) { return 7; }
int sbx_wl_error(void) { return SBX_WL_E_LINK_LOST; }
int sbx_wl_error_text(char *out, int cap)
{
    return format(out, cap, "%s", "no Winlink in the simulator");
}
int sbx_wl_event(char *mid, int *err) { (void)mid, (void)err; return 0; }
void sbx_wl_progress(uint32_t *done, uint32_t *total) { *done = *total = 0; }
int sbx_wlcms_begin(const char *code, uint32_t now_ms) { (void)code, (void)now_ms; return -1; }
void sbx_wlcms_rx(const uint8_t *d, int n) { (void)d, (void)n; }
int sbx_wlcms_tx(uint8_t *out, int cap) { (void)out, (void)cap; return 0; }
void sbx_wlcms_tick(uint32_t now_ms, int idle) { (void)now_ms, (void)idle; }
void sbx_wlcms_link_lost(void) {}
int sbx_wlcms_state(void) { return 4; }
int sbx_wlcms_login_error(void) { return SBX_WLCMS_E_LINK_LOST; }
int sbx_wlcms_error_text(char *out, int cap) { return format(out, cap, "%s", ""); }

/* ---- "compression": a copy after the mark 'S' 'B' */
int sbx_wl_compress(const uint8_t *in, int len, uint8_t *out, int cap)
{
    if (len + 2 > cap)
        return -1;
    out[0] = 'S';
    out[1] = 'B';
    memcpy(out + 2, in, (unsigned)len);
    return len + 2;
}
int sbx_wl_decompress(const uint8_t *in, int len, uint8_t *out, int cap)
{
    if (len < 2 || in[0] != 'S' || in[1] != 'B')
        return -4;
    if (len - 2 > cap)
        return -1;
    memcpy(out, in + 2, (unsigned)(len - 2));
    return len - 2;
}
int sbx_wl_compressed_size(const uint8_t *in, int len) { (void)in; return len + 2; }

/* ---- writing a message */
static uint8_t *mb;
static int mcap, mlen, mstage;

void sbx_wl_make_mid(const uint8_t *seed, int len, char out[13])
{
    uint32_t h = 2166136261u;

    for (int i = 0; i < len; i++)
        h = (h ^ seed[i]) * 16777619u;
    for (int i = 0; i < 12; i++, h = h * 1103515245u + 12345u)
        out[i] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789"[(h >> 16) % 36];
    out[12] = 0;
}

static int add(const char *s, int n)
{
    if (mlen + n > mcap)
        return SBX_WL_M_FULL;
    memcpy(mb + mlen, s, (unsigned)n);
    mlen += n;
    return 0;
}

static int line(const char *a, const char *b)
{
    char t[160];
    int n = format(t, sizeof t, "%s%s\r\n", a, b);

    return add(t, n);
}

int sbx_wl_msg_begin(uint8_t *buf, int cap, const char *mid, int y, int mo, int d, int hh, int mm,
                     const char *from, const char *subject, const char *mbo)
{
    char t[32];

    (void)mbo;
    mb = buf;
    mcap = cap;
    mlen = 0;
    mstage = 1;
    format(t, sizeof t, "%04d/%02d/%02d %02d:%02d", y, mo, d, hh, mm);
    if (line("Mid: ", mid) || line("Date: ", t) || line("From: ", from) || line("Subject: ", subject))
        return SBX_WL_M_FULL;
    return 0;
}
int sbx_wl_msg_to(const char *a) { return mstage == 1 ? line("To: ", a) : SBX_WL_M_ORDER; }
int sbx_wl_msg_cc(const char *a) { return mstage == 1 ? line("Cc: ", a) : SBX_WL_M_ORDER; }
int sbx_wl_msg_file(const char *name, uint32_t size) { (void)name, (void)size; return SBX_WL_M_FILES; }
int sbx_wl_msg_body(const uint8_t *d, int n)
{
    char t[24];

    if (mstage != 1)
        return SBX_WL_M_ORDER;
    mstage = 2;
    format(t, sizeof t, "Body: %d\r\n\r\n", n);
    if (add(t, (int)strlen(t)))
        return SBX_WL_M_FULL;
    return add((const char *)d, n);
}
int sbx_wl_msg_file_data(const uint8_t *d, int n) { (void)d, (void)n; return SBX_WL_M_FILES; }
int sbx_wl_msg_finish(void)
{
    if (mstage != 2)
        return SBX_WL_M_MISSING;
    mstage = 0;
    return mlen;
}

/* ---- reading one */
int sbx_wl_read_check(const uint8_t *raw, int len) { return raw && len > 0 ? 0 : -1; }

int sbx_wl_read_header(const uint8_t *raw, int len, const char *name, int index, char *out, int cap)
{
    int i = 0, k = (int)strlen(name);

    while (i < len) {
        int e = i;

        while (e < len && raw[e] != '\r')
            e++;
        if (e == i)
            return -1;                  /* the headers' end */
        if (e - i > k + 1 && !memcmp(raw + i, name, (unsigned)k) && raw[i + k] == ':' && index-- == 0) {
            int s = i + k + 1, n = 0;

            while (s < e && raw[s] == ' ')
                s++;
            while (s < e && n < cap - 1)
                out[n++] = (char)raw[s++];
            out[n] = 0;
            return n;
        }
        i = e + 2;
    }
    return -1;
}

int sbx_wl_read_body(const uint8_t *raw, int len, int *offset)
{
    char t[16];
    int n = 0;

    if (sbx_wl_read_header(raw, len, "Body", 0, t, sizeof t) < 0)
        return -1;
    for (int i = 0; t[i] >= '0' && t[i] <= '9'; i++)
        n = n * 10 + t[i] - '0';
    for (int i = 0; i + 3 < len; i++)
        if (raw[i] == '\r' && raw[i + 1] == '\n' && raw[i + 2] == '\r' && raw[i + 3] == '\n') {
            *offset = i + 4;
            return *offset + n <= len ? n : -1;
        }
    return -1;
}

int sbx_wl_read_file(const uint8_t *raw, int len, int index, char *name, int cap, int *offset)
{
    (void)raw, (void)len, (void)index, (void)name, (void)cap, (void)offset;
    return -1;
}

/* ---- the gateway list: none ever read */
void sbx_wlgw_import_begin(void) {}
int sbx_wlgw_import_feed(const uint8_t *d, int n, sbx_wlgw_emit emit, void *ctx)
{
    (void)d, (void)n, (void)emit, (void)ctx;
    return 0;
}
int sbx_wlgw_import_finish(uint32_t fetched, uint8_t header[SBX_WLGW_HEADER_LEN], int *gateways, int *dropped)
{
    (void)fetched, (void)header;
    *gateways = *dropped = 0;
    return -2;
}
int sbx_wlgw_api_error(char *out, int cap) { return format(out, cap, "%s", ""); }
int sbx_wlgw_query_begin(int32_t lat, int32_t lon, uint32_t km, uint32_t bands, uint32_t fams, uint32_t now,
                         uint32_t age, int pub)
{
    (void)lat, (void)lon, (void)km, (void)bands, (void)fams, (void)now, (void)age, (void)pub;
    return 0;
}
int sbx_wlgw_query_modem(const char *name) { (void)name; return 0; }
int sbx_wlgw_query_other(int i, char *out, int cap) { (void)i, (void)out, (void)cap; return -1; }
int sbx_wlgw_query_feed(const uint8_t *d, int n) { (void)d, (void)n; return 0; }
int sbx_wlgw_query_finish(uint32_t *fetched, int *total)
{
    *fetched = 0;
    *total = 0;
    return -2;
}
int sbx_wlgw_get(int i, struct sbx_wlgw *out) { (void)i, (void)out; return -1; }
int sbx_wlgw_catalog_body(const char *item, uint8_t *out, int cap)
{
    int n = (int)strlen(item);

    if (!n)
        return -1;
    if (n + 2 > cap)
        return -2;
    memcpy(out, item, (unsigned)n);
    out[n] = '\r';
    out[n + 1] = '\n';
    return n + 2;
}
