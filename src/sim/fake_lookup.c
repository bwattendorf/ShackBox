/* A stand-in for shackbox-modes' card cache of call lookups
 * (shackbox_lookup.h: sbx_lookup_cache_*), for the simulator, which links
 * no Rust library, and for tests/test_lookup_view.c when the library's PC
 * build is not there. Not the library's format: a record here is a
 * SBX_LOOKUP_CACHE_LEN-byte slot starting "SBLK", the fields at fixed
 * places, no CRC (sbx_lookup_cache_pack writes the same, so the test makes
 * its file either way). The library's own format, CRC and freshness are
 * tested in shackbox-modes (crates/lookups) and through its PC build by
 * tests/test_lookup_view.c. Nothing here fetches, logs in or writes. */
#include <string.h>
#include "shackbox_lookup.h"

#define MAGIC "SBLK"
/* where each field is in a slot */
enum { O_SRC = 4, O_FETCHED = 5, O_CALL = 9, O_NAME = O_CALL + 13, O_QTH = O_NAME + 41, O_STATE = O_QTH + 33,
       O_COUNTRY = O_STATE + 17, O_GRID = O_COUNTRY + 33, O_DXCC = O_GRID + 9, O_CQ = O_DXCC + 2, O_ITU,
       O_DMR, O_END = O_DMR + 4 };
_Static_assert(O_END <= SBX_LOOKUP_CACHE_LEN, "a stand-in record fits a slot");

const char *sbx_lookup_name(int service)
{
    static const char *const names[] = { "QRZ", "HamQTH", "RadioID", "aprs.fi" };

    return service >= SBX_LOOKUP_QRZ && service <= SBX_LOOKUP_APRSFI ? names[service] : "?";
}

const char *sbx_lookup_aprsfi_credit(void)
{
    return "Data: aprs.fi (https://aprs.fi/)";
}

static uint32_t le32(const uint8_t *p)
{
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

static void put32(uint8_t *p, uint32_t v)
{
    for (int i = 0; i < 4; i++, v >>= 8)
        p[i] = (uint8_t)v;
}

/* @n bytes of text at @p into @out (NUL-ended in @n) */
static void text(char *out, const uint8_t *p, int n)
{
    memcpy(out, p, (size_t)n);
    out[n - 1] = 0;
}

int sbx_lookup_cache_pack(const struct sbx_lookup_rec *r, uint8_t *buf, uint32_t size)
{
    if (!r || !buf || size < SBX_LOOKUP_CACHE_LEN || !r->call[0] || r->source < SBX_LOOKUP_QRZ ||
        r->source > SBX_LOOKUP_APRSFI)
        return -1;
    memset(buf, 0, SBX_LOOKUP_CACHE_LEN);
    memcpy(buf, MAGIC, 4);
    buf[O_SRC] = (uint8_t)r->source;
    put32(buf + O_FETCHED, r->fetched);
    memcpy(buf + O_CALL, r->call, 12);
    memcpy(buf + O_NAME, r->name, 40);
    memcpy(buf + O_QTH, r->qth, 32);
    memcpy(buf + O_STATE, r->state, 16);
    memcpy(buf + O_COUNTRY, r->country, 32);
    memcpy(buf + O_GRID, r->grid, 8);
    buf[O_DXCC] = (uint8_t)r->dxcc;
    buf[O_DXCC + 1] = (uint8_t)(r->dxcc >> 8);
    buf[O_CQ] = r->cq;
    buf[O_ITU] = r->itu;
    put32(buf + O_DMR, r->dmr_id);
    return SBX_LOOKUP_CACHE_LEN;
}

int sbx_lookup_cache_unpack(const uint8_t *b, uint32_t len, struct sbx_lookup_rec *out)
{
    if (!b || !out || len < SBX_LOOKUP_CACHE_LEN || memcmp(b, MAGIC, 4) || b[O_SRC] > SBX_LOOKUP_APRSFI || !b[O_CALL])
        return -1;
    memset(out, 0, sizeof *out);
    out->source = b[O_SRC];
    out->fetched = le32(b + O_FETCHED);
    text(out->call, b + O_CALL, 13);
    text(out->name, b + O_NAME, 41);
    text(out->qth, b + O_QTH, 33);
    text(out->state, b + O_STATE, 17);
    text(out->country, b + O_COUNTRY, 33);
    text(out->grid, b + O_GRID, 9);
    out->dxcc = (uint16_t)(b[O_DXCC] | b[O_DXCC + 1] << 8);
    out->cq = b[O_CQ];
    out->itu = b[O_ITU];
    out->dmr_id = le32(b + O_DMR);
    return 0;
}

/* the library's: 30 days, aprs.fi 15 minutes */
int sbx_lookup_cache_fresh(const struct sbx_lookup_rec *r, uint32_t now)
{
    uint32_t keep = r && r->source == SBX_LOOKUP_APRSFI ? 15 * 60u : 30 * 86400u;

    return r && r->fetched <= now && now - r->fetched < keep;
}

int sbx_lookup_cache_find(const uint8_t *file, uint32_t len, int service, const char *call,
                          struct sbx_lookup_rec *out)
{
    struct sbx_lookup_rec r;
    int found = 0;

    if (!file || !call || !out)
        return -1;
    for (uint32_t at = 0; at + SBX_LOOKUP_CACHE_LEN <= len; at += SBX_LOOKUP_CACHE_LEN)
        if (!sbx_lookup_cache_unpack(file + at, SBX_LOOKUP_CACHE_LEN, &r) && r.source == service &&
            !strcmp(r.call, call) && (!found || r.fetched > out->fetched)) {
            *out = r;
            found = 1;
        }
    return found ? 0 : -1;
}
