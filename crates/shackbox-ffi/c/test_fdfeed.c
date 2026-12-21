/* Host check of the Field Day web page's feed through the C interface,
 * the way the firmware would serve it: log contacts, take another node's
 * ENTRY (noting its sender for "heard"), claim bonuses, then write the
 * feed and check the board's numbers in the text, page through the dupe
 * sheet with a small buffer, and check the refusals; the same on a log in
 * the caller's memory (sbx_fdnet_feed_json_in).
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <stdlib.h>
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

/* Node 7's ENTRY 1: K2XYZ on 40 m digital at time 900. Its length. */
static int entry7(uint8_t *e)
{
    int n = 0;
    e[n++] = 'F'; e[n++] = 'D'; e[n++] = 1; e[n++] = 3; e[n++] = 7;
    e[n++] = 7; n = put32(e, n, 1); e[n++] = 0;
    n = put32(e, n, 900); n = put32(e, n, 7074); e[n++] = SBX_FDNET_DIGITAL;
    n = put_text(e, n, "K2XYZ"); n = put_text(e, n, "5A"); n = put_text(e, n, "EMA");
    uint16_t c = crc16(e, n);
    e[n++] = (uint8_t)c; e[n++] = (uint8_t)(c >> 8);
    return n;
}

static char out[SBX_FDNET_FEED_HEAD_MAX + 4096];

static int has(const char *s, const char *want, int code)
{
    if (!strstr(s, want)) {
        printf("FAIL fdfeed %d: no %s in\n%s\n", code, want, s);
        return 0;
    }
    return 1;
}

/* Count the calls in a page; *next gets worked.next, or -1 for none. */
static int page(const char *s, long *next)
{
    const char *c = strstr(s, "\"calls\":[");
    if (!c) return -1;
    int n = 0;
    for (const char *p = c + 9; *p && *p != '}'; p++)
        if (p[0] == '[' && p[1] == '"') n++;
    const char *x = strstr(s, "],\"next\":");
    *next = x ? strtol(x + 9, 0, 10) : -1;
    return n;
}

static int feed(const struct sbx_fdnet_feed_in *in, uint32_t from, int cap)
{
    memset(out, 0, sizeof out);
    return sbx_fdnet_feed_json(in, from, (uint8_t *)out, cap);
}

int main(void)
{
    uint8_t m[SBX_FDNET_MSG_MAX];
    struct sbx_fdnet_heard heard[4];
    int nh = 0;
    if (sbx_fdnet_init(3)) return 1;
    if (sbx_fdnet_log(1000, 14030, SBX_FDNET_CW, "K1ABC", "2A", "CT", m, sizeof m) <= 0) return 2;
    if (sbx_fdnet_log(1100, 14031, SBX_FDNET_CW, "K1ABC", "2A", "CT", m, sizeof m) <= 0) return 3; /* dupe */
    if (sbx_fdnet_log(1200, 7200, SBX_FDNET_PHONE, "N0CALL", "1D", "RI", m, sizeof m) <= 0) return 4;

    uint8_t e[64];
    int n = entry7(e);
    int who = sbx_fdnet_sender(e, n);
    if (who != 7) return 5;
    heard[nh].node = who; heard[nh].utc = 1797599990; nh++;
    sbx_fdnet_receive(e, n, 0, 0);

    struct sbx_fdnet_bonus bonus[2] = { { 1, 0 }, { 5, 4 } };   /* media 100, 4 messages 40 */
    struct sbx_fdnet_feed_in in = {
        .utc = 1797600000, .call = "N0CALL", .transmitters = 3, .class_letter = 'A',
        .section = "CT", .max_mw = 100000, .natural = 0,
        .bonus = bonus, .n_bonus = 2, .heard = heard, .n_heard = nh,
    };
    n = feed(&in, 0, sizeof out);
    if (n <= 0 || n >= (int)sizeof out || (int)strlen(out) != n) { printf("FAIL fdfeed: length %d\n", n); return 6; }
    /* Counting: K1ABC CW 2, N0CALL phone 1, K2XYZ digital 2 = 5 points;
     * x2 (100 W) + 140 bonus. */
    if (!has(out, "\"score\":{\"contacts\":3,\"dupes\":1,\"voided\":0,\"points\":5,\"mult\":2,\"bonus\":140,\"total\":150,", 7)) return 7;
    if (!has(out, "\"club\":{\"power_mw\":100000,\"natural\":false,\"call\":\"N0CALL\",\"class\":\"3A\",\"section\":\"CT\"}", 8)) return 8;
    if (!has(out, "{\"node\":3,\"me\":true,\"entries\":3,\"contacts\":2,\"dupes\":1,", 9)) return 9;
    if (!has(out, "{\"node\":7,\"entries\":1,\"contacts\":1,\"dupes\":0,\"voided\":0,\"points\":2,\"rate10\":0,\"rate60\":0,\"last_qso\":900,\"heard\":1797599990}", 10)) return 10;
    if (!has(out, "{\"band\":\"40m\",\"cw\":0,\"ph\":1,\"dg\":1,\"dupes\":0},{\"band\":\"20m\",\"cw\":1,\"ph\":0,\"dg\":0,\"dupes\":1}", 11)) return 11;
    if (!has(out, "\"worked\":{\"from\":0,\"calls\":[[\"K1ABC\",\"20m CW\"],[\"N0CALL\",\"40m PH\"],[\"K2XYZ\",\"40m DG\"]]}}", 12)) return 12;

    /* Page through with a buffer that holds the board and about one call. */
    n = feed(&in, 1000, sizeof out);   /* from past the end: the board alone */
    int head = n;
    long next = 0;
    int calls = 0, pages = 0;
    uint32_t from = 0;
    for (;;) {
        n = feed(&in, from, head + 40);   /* room for one call a page */
        if (n <= 0) { printf("FAIL fdfeed: page from %u gave %d\n", from, n); return 13; }
        int k = page(out, &next);
        if (k < 0) return 14;
        calls += k; pages++;
        if (next < 0) break;
        if ((uint32_t)next <= from || pages > 10) return 15;
        from = (uint32_t)next;
    }
    if (calls != 3 || pages != 3) { printf("FAIL fdfeed: %d calls in %d pages\n", calls, pages); return 16; }

    /* Refusals and limits. */
    if (feed(&in, 0, 50) != 0) return 17;   /* too small: nothing, never part */
    struct sbx_fdnet_feed_in bad = in;
    bad.class_letter = 'Z';
    if (feed(&bad, 0, sizeof out) != -2) return 18;
    bad = in; bad.transmitters = 100;
    if (feed(&bad, 0, sizeof out) != -2) return 19;
    if (sbx_fdnet_feed_json(0, 0, (uint8_t *)out, sizeof out) != -4) return 20;
    int elen = entry7(e);
    if (sbx_fdnet_sender(e, elen - 1) != -1) return 21;   /* cut */
    e[6] ^= 1;
    if (sbx_fdnet_sender(e, elen) != -1) return 22;       /* damaged */

    /* The same on lent memory. */
    uint32_t sz = sbx_fdnet_work_size();
    void *w = malloc(sz);
    if (!w || sbx_fdnet_work_init(w, sz) || sbx_fdnet_init_in(w, 9)) return 23;
    if (sbx_fdnet_log_in(w, 50, 21050, SBX_FDNET_CW, "K1ABC", "1B", "CT", m, sizeof m) <= 0) return 24;
    n = sbx_fdnet_feed_json_in(w, &in, 0, (uint8_t *)out, sizeof out);
    if (n <= 0) return 25;
    out[n] = 0;
    if (!has(out, "\"me\":9,", 26) || !has(out, "[\"K1ABC\",\"15m CW\"]", 27)) return 27;
    /* The log for download on the same work: one contact, a page of it. */
    n = sbx_fdnet_log_json_in(w, &in, 0, (uint8_t *)out, sizeof out);
    if (n <= 0) return 30;
    out[n] = 0;
    if (!has(out, "\"from\":0,\"qsos\":[[9,1,50,21050,\"CW\",\"K1ABC\",\"1B\",\"CT\",1]]}", 31)) return 31;
    if (sbx_fdnet_log_json_in(w, &in, 0, (uint8_t *)out,
                              SBX_FDNET_LOG_HEAD_MAX + SBX_FDNET_LOG_QSO_MAX + 20) <= 0) return 32;
    if (sbx_fdnet_log_json_in(w, &in, 0, (uint8_t *)out, 40) != 0) return 33;
    sbx_fdnet_work_done(w);
    if (sbx_fdnet_feed_json_in(w, &in, 0, (uint8_t *)out, sizeof out) != SBX_FDNET_BAD_WORK) return 28;
    if (sbx_fdnet_log_json_in(w, &in, 0, (uint8_t *)out, sizeof out) != SBX_FDNET_BAD_WORK) return 34;
    free(w);

    printf("test_fdfeed: ok (feed %d bytes, board %d)\n", (int)strlen(out), head);
    return 0;
}
