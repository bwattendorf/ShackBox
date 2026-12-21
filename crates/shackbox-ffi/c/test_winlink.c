/* Host check of the Winlink C interface the way the firmware would use
 * it: write a message, compress it into a RAM "card" outbox, run a B2F
 * session as client against a hand-written gateway (bytes from the
 * protocol description, made-up calls and a made-up password), and read
 * the received message back.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_winlink.h"

#define CAP 4096
static uint8_t out_c[CAP]; static int out_clen; static uint32_t out_size;
static char out_mid[13]; static int out_left = 1;
static uint8_t in_c[CAP]; static int in_len; static char in_mid[13]; static int in_ok = -1;
static int results[3];

static int ob_len(void *c) { (void)c; return out_left; }
static int ob_info(void *c, int i, struct sbx_wl_out_info *o)
{
    (void)c;
    if (i != 0 || !out_left) return 0;
    strcpy(o->mid, out_mid); o->size = out_size; o->csize = (uint32_t)out_clen;
    strcpy(o->title, "Hello from C");
    return 1;
}
static int ob_read(void *c, const char *mid, uint32_t off, uint8_t *b, int cap)
{
    (void)c;
    if (strcmp(mid, out_mid) || (int)off > out_clen) return 0;
    int n = out_clen - (int)off; if (n > cap) n = cap;
    memcpy(b, out_c + off, (size_t)n);
    return n;
}
static void ob_result(void *c, const char *mid, int r)
{
    (void)c;
    if (!strcmp(mid, out_mid) && r >= 0 && r < 3) results[r]++;
    if (r == SBX_WL_SENT || r == SBX_WL_ALREADY_HAD) out_left = 0;
}
static int ib_offer(void *c, const char *mid, uint32_t s, uint32_t cs, uint32_t *resume)
{
    (void)c; (void)s; (void)resume;
    if (cs > CAP) return SBX_WL_DEFER;
    strcpy(in_mid, mid);
    return SBX_WL_ACCEPT;
}
static int ib_write(void *c, const char *mid, uint32_t off, const uint8_t *d, int n)
{
    (void)c;
    if (strcmp(mid, in_mid) || off + (uint32_t)n > CAP) return 0;
    memcpy(in_c + off, d, (size_t)n);
    if ((int)off + n > in_len) in_len = (int)off + n;
    return 1;
}
static int ib_read(void *c, const char *mid, uint32_t off, uint8_t *b, int cap)
{
    (void)c; (void)mid; (void)off; (void)b; (void)cap;
    return 0;
}
static void ib_done(void *c, const char *mid, int ok) { (void)c; (void)mid; in_ok = ok; }
static int asked;
static int pw(void *c, const char *call, char *out, int cap)
{
    (void)c;
    asked++;
    if (strcmp(call, "N0CALL") || cap < 20) return 0;
    memcpy(out, "test-not-a-password", 19);
    return 19;
}

static uint8_t txb[CAP]; static int txn;
static void pump(void)
{
    int n;
    while ((n = sbx_wl_tx(txb + txn, 97)) > 0) txn += n;
}
static void feed(const char *s) { sbx_wl_rx((const uint8_t *)s, (int)strlen(s)); pump(); }

int main(void)
{
    /* write and compress the outgoing message */
    static uint8_t msg[2048];
    sbx_wl_make_mid((const uint8_t *)"N0CALL 2026-12-18 1", 19, out_mid);
    if (strlen(out_mid) != 12) return 1;
    if (sbx_wl_msg_begin(msg, sizeof msg, out_mid, 2026, 12, 18, 15, 4, "N0CALL", "Hello from C", "N0CALL")) return 2;
    if (sbx_wl_msg_body((const uint8_t *)"x", 1) != SBX_WL_M_MISSING) return 3; /* no To yet */
    if (sbx_wl_msg_to("N0GATE") || sbx_wl_msg_file("pos.txt", 5)) return 4;
    const char *body = "Camped at the lake, all well. 73\r\n";
    if (sbx_wl_msg_body((const uint8_t *)body, (int)strlen(body))) return 5;
    if (sbx_wl_msg_finish() != SBX_WL_M_ORDER) return 6; /* attachment missing */
    if (sbx_wl_msg_begin(msg, sizeof msg, out_mid, 2026, 12, 18, 15, 4, "N0CALL", "Hello from C", "N0CALL")) return 7;
    sbx_wl_msg_to("N0GATE"); sbx_wl_msg_file("pos.txt", 5);
    sbx_wl_msg_body((const uint8_t *)body, (int)strlen(body));
    if (sbx_wl_msg_file_data((const uint8_t *)"41N71", 5)) return 8;
    int mlen = sbx_wl_msg_finish();
    if (mlen <= 0) return 9;
    out_size = (uint32_t)mlen;
    out_clen = sbx_wl_compress(msg, mlen, out_c, CAP);
    if (out_clen <= 6 || sbx_wl_compressed_size(out_c, out_clen) != mlen) return 10;

    struct sbx_wl_store_ops ops = { 0, ob_len, ob_info, ob_read, ob_result, ib_offer, ib_write, ib_read, ib_done, pw };
    sbx_wl_set_store(&ops);
    if (sbx_wl_config(SBX_WL_CLIENT, "N0CALL", "N0GATE", "FN31", 100, 0)) return 11;
    sbx_wl_start(1000);
    feed("[WL2K-5.0-B2FWIHJM$]\r;PQ: 23753528\rCMS>\r");
    if (asked != 1 || sbx_wl_state() != 2) { printf("FAIL winlink: state %d asked %d\n", sbx_wl_state(), asked); return 12; }
    if (memmem(txb, (size_t)txn, "test-not-a-password", 19)) { printf("FAIL winlink: password on the link\n"); return 13; }
    if (!memmem(txb, (size_t)txn, ";PR: ", 5) || !memmem(txb, (size_t)txn, "FC EM ", 6)) return 14;
    txn = 0;
    feed("FS +\r");
    /* framed data: SOH header, STX blocks, EOT and a checksum to zero */
    if (txb[0] != 1 || txb[txn - 2] != 4) return 15;
    {
        int i = 2 + txb[1], got = 0; uint8_t sum = 0;
        while (txb[i] == 2) {
            int n = txb[i + 1] ? txb[i + 1] : 256;
            for (int k = 0; k < n; k++) sum += txb[i + 2 + k];
            if (memcmp(txb + i + 2, out_c + got, (size_t)n)) return 16;
            got += n; i += 2 + n;
        }
        if (got != out_clen || (uint8_t)(sum + txb[i + 1]) != 0) return 17;
    }
    txn = 0;

    /* the gateway's turn: FF (nothing for us); we answer FQ and are done */
    feed("FF\r");
    if (results[SBX_WL_SENT] != 1 || out_left) return 18;
    if (txn != 3 || memcmp(txb, "FQ\r", 3) || sbx_wl_state() != 6) return 19;
    char mid[13]; int err, k, sent = 0, done = 0, logged = 0;
    while ((k = sbx_wl_event(mid, &err))) {
        if (k == SBX_WL_EV_SENT && !strcmp(mid, out_mid)) sent++;
        if (k == SBX_WL_EV_DONE) done++;
        if (k == SBX_WL_EV_LOGGED_IN) logged++;
    }
    if (sent != 1 || done != 1 || logged != 1) return 20;

    /* a second session where the gateway sends us our own message back
     * (built here byte by byte as a gateway would) */
    out_left = 0; txn = 0;
    sbx_wl_start(5000);
    feed("[WL2K-5.0-B2FWIHJM$]\rCMS>\r");
    if (asked != 1) return 21; /* no challenge: no password asked for */
    txn = 0;
    char prop[80], line[120];
    snprintf(prop, sizeof prop, "FC EM %s %u %d 0", out_mid, (unsigned)out_size, out_clen);
    unsigned s = 13;
    for (const char *p = prop; *p; p++) s += (unsigned char)*p;
    snprintf(line, sizeof line, "%s\rF> %02X\r", prop, (256 - s % 256) % 256);
    feed(line);
    if (txn != 5 || memcmp(txb, "FS +\r", 5)) { printf("FAIL winlink: answer %.*s\n", txn, txb); return 22; }
    txn = 0;
    static uint8_t frame[CAP + 64];
    int f = 0; uint8_t sum = 0;
    frame[f++] = 1; frame[f++] = (uint8_t)(strlen("Hi") + 1 + 2);
    memcpy(frame + f, "Hi\0" "0\0", 5); f += 5;
    for (int at = 0; at < out_clen; at += 250) {
        int n = out_clen - at < 250 ? out_clen - at : 250;
        frame[f++] = 2; frame[f++] = (uint8_t)n;
        memcpy(frame + f, out_c + at, (size_t)n); f += n;
        for (int j = 0; j < n; j++) sum += out_c[at + j];
    }
    frame[f++] = 4; frame[f++] = (uint8_t)(0 - sum);
    sbx_wl_rx(frame, f); pump();
    if (in_ok != 1 || in_len != out_clen) return 23;
    static uint8_t plain[2048];
    int pl = sbx_wl_decompress(in_c, in_len, plain, sizeof plain);
    if (pl != mlen || memcmp(plain, msg, (size_t)mlen)) return 24;
    char val[64]; int off;
    if (sbx_wl_read_check(plain, pl) || sbx_wl_read_header(plain, pl, "subject", 0, val, sizeof val) != 12 || strcmp(val, "Hello from C")) return 25;
    if (sbx_wl_read_header(plain, pl, "To", 1, val, sizeof val) != -1) return 26;
    int bl = sbx_wl_read_body(plain, pl, &off);
    if (bl != (int)strlen(body) || memcmp(plain + off, body, (size_t)bl)) return 27;
    char fname[32];
    int fl = sbx_wl_read_file(plain, pl, 0, fname, sizeof fname, &off);
    if (fl != 5 || strcmp(fname, "pos.txt") || memcmp(plain + off, "41N71", 5)) return 28;
    /* our turn: nothing; FF, then the gateway's FQ ends it */
    if (txn != 3 || memcmp(txb, "FF\r", 3)) return 29;
    feed("FQ\r");
    if (sbx_wl_state() != 6) return 30;

    /* a damaged copy is refused by the CRC */
    in_c[10] ^= 1;
    if (sbx_wl_decompress(in_c, in_len, plain, sizeof plain) != -3) return 31;
    printf("PASS winlink: message %d bytes, %d compressed, sent and received over B2F, attachment read back\n", mlen, out_clen);
    return 0;
}
