/* Host check of the Field Day network log C interface the way the
 * ShackBox firmware would call it: log contacts, see dupes and the score,
 * strike one out, take an ENTRY heard from another node (made here by
 * hand, CRC included), and answer that node's STATUS with a REQUEST.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_fdnet.h"

static uint16_t crc16(const uint8_t *d, int n)
{
    uint16_t c = 0xFFFF;
    for (int i = 0; i < n; i++) {
        c ^= d[i];
        for (int k = 0; k < 8; k++)
            c = (c & 1) ? (uint16_t)((c >> 1) ^ 0x8408) : (uint16_t)(c >> 1);
    }
    return (uint16_t)~c;
}

static int put32(uint8_t *b, int n, uint32_t v)
{
    for (int k = 0; k < 4; k++) b[n++] = (uint8_t)(v >> (8 * k));
    return n;
}

static int put_text(uint8_t *b, int n, const char *s)
{
    b[n++] = (uint8_t)strlen(s);
    memcpy(b + n, s, strlen(s));
    return n + (int)strlen(s);
}

static uint8_t sent[256];
static int sent_len;
static void send_cb(void *ctx, const uint8_t *msg, int len)
{
    (void)ctx;
    memcpy(sent, msg, (size_t)len);
    sent_len = len;
}

int main(void)
{
    uint8_t m[SBX_FDNET_MSG_MAX];
    if (sbx_fdnet_init(0) != -2) return 1;
    if (sbx_fdnet_init(3)) return 2;
    int n1 = sbx_fdnet_log(1000, 14030, SBX_FDNET_CW, "k2xyz", "2a", "ct", m, sizeof m);
    int n2 = sbx_fdnet_log(1100, 7040, SBX_FDNET_CW, "K2XYZ", "2A", "CT", m, sizeof m);
    int n3 = sbx_fdnet_log(1200, 14250, SBX_FDNET_PHONE, "K1ABC", "1D", "RI", m, sizeof m);
    if (n1 <= 0 || n2 <= 0 || n3 <= 0 || n3 > SBX_FDNET_MSG_MAX) return 3;
    if (sbx_fdnet_log(1300, 5000, SBX_FDNET_CW, "K2XYZ", "2A", "CT", m, sizeof m) != -2) return 4;
    if (sbx_fdnet_is_dupe(14060, SBX_FDNET_CW, "K2XYZ") != 1 || sbx_fdnet_is_dupe(21030, SBX_FDNET_CW, "K2XYZ") != 0) return 5;

    /* Node 7 logged K2XYZ on 20 m CW before us (time 900): an ENTRY. */
    uint8_t e[64];
    int n = 0;
    e[n++] = 'F'; e[n++] = 'D'; e[n++] = 1; e[n++] = 3; e[n++] = 7;
    e[n++] = 7; n = put32(e, n, 1); e[n++] = 0;
    n = put32(e, n, 900); n = put32(e, n, 14010); e[n++] = 0;
    n = put_text(e, n, "K2XYZ"); n = put_text(e, n, "5A"); n = put_text(e, n, "EMA");
    uint16_t c = crc16(e, n);
    e[n++] = (uint8_t)c; e[n++] = (uint8_t)(c >> 8);
    sbx_fdnet_receive(e, n, send_cb, 0);
    struct sbx_fdnet_tally t;
    sbx_fdnet_tally(&t);
    /* Node 7's K2XYZ counts; ours on 20 m is now the dupe. */
    if (t.contacts != 3 || t.dupes != 1 || t.points != 5 || t.entries != 4) {
        printf("FAIL fdnet: %u contacts %u dupes %u points\n", t.contacts, t.dupes, t.points);
        return 6;
    }
    struct sbx_fdnet_entry en;
    if (!sbx_fdnet_entry(0, &en) || en.state != 0 || strcmp(en.call, "K2XYZ") != 0) return 7;
    if (!sbx_fdnet_entry(3, &en) || en.node != 7 || en.state != 1 || sbx_fdnet_entry(4, &en)) return 8;

    /* A damaged copy changes nothing. */
    e[10] ^= 1;
    sbx_fdnet_receive(e, n, send_cb, 0);
    sbx_fdnet_tally(&t);
    if (t.entries != 4) return 9;

    /* Node 7 says it has 3 entries of its own: we ask it for 2 and 3. */
    n = 0;
    e[n++] = 'F'; e[n++] = 'D'; e[n++] = 1; e[n++] = 1; e[n++] = 7;
    e[n++] = 1; e[n++] = 7; n = put32(e, n, 3);
    c = crc16(e, n);
    e[n++] = (uint8_t)c; e[n++] = (uint8_t)(c >> 8);
    sbx_fdnet_receive(e, n, send_cb, 0);
    if (sent_len != 14 || sent[3] != 2 || sent[4] != 3 || sent[5] != 7 || sent[6] != 7 || sent[7] != 2 ||
        sent[11] != 2) {
        printf("FAIL fdnet: request %d bytes\n", sent_len);
        return 10;
    }

    /* Strike out our 40 m contact. */
    if (sbx_fdnet_void(3, 2, m, sizeof m) <= 0) return 11;
    sbx_fdnet_tally(&t);
    if (t.contacts != 2 || t.voided != 1 || t.points != 3) return 12;
    if (sbx_fdnet_status(m, sizeof m) <= 0) return 13;
    printf("PASS fdnet: %u entries, %u counting, %u dupe, %u struck out, %u points\n", t.entries, t.contacts,
           t.dupes, t.voided, t.points);
    return 0;
}
