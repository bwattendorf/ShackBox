/* Host check of the Winlink card mailbox (sbx_wlbox_*) the way the
 * firmware would use it: a RAM "card" behind the file callbacks, two
 * messages written, one sent to a hand-written gateway with the mailbox
 * as the session's store, one received, listed, read, marked read,
 * deleted, and everything still there after a remount. Made-up calls
 * and an obviously fake password, which must never reach the card.
 *   make -C crates/shackbox-ffi/c test */
#include <stdio.h>
#include <string.h>
#include "shackbox_winlink.h"

#define NF 32
#define FCAP 16384
static struct { char name[13]; uint8_t d[FCAP]; int len; int used; } card[NF];

static int find(const char *n)
{
    for (int i = 0; i < NF; i++) if (card[i].used && !strcmp(card[i].name, n)) return i;
    return -1;
}
static int f_read(void *c, const char *n, uint32_t off, uint8_t *b, int cap)
{
    (void)c; int i = find(n);
    if (i < 0 || (int)off > card[i].len) return -1;
    int k = card[i].len - (int)off; if (k > cap) k = cap;
    memcpy(b, card[i].d + off, (size_t)k);
    return k;
}
static int f_write(void *c, const char *n, uint32_t off, const uint8_t *d, int len)
{
    (void)c; int i = find(n);
    if (i < 0) {
        for (i = 0; i < NF && card[i].used; i++) {}
        if (i == NF) return -1;
        card[i].used = 1; card[i].len = 0; strncpy(card[i].name, n, 12);
    }
    if ((int)off > card[i].len || (int)off + len > FCAP) return -1;
    memcpy(card[i].d + off, d, (size_t)len);
    card[i].len = (int)off + len;
    return 0;
}
static int32_t f_size(void *c, const char *n) { (void)c; int i = find(n); return i < 0 ? -1 : card[i].len; }
static int f_remove(void *c, const char *n) { (void)c; int i = find(n); if (i >= 0) card[i].used = 0; return 0; }

static const char *PW = "test-not-a-password";
static int asked;
static int pw(void *c, const char *call, char *out, int cap)
{
    (void)c; asked++;
    if (strcmp(call, "W1BAW") || cap < 20) return 0;
    memcpy(out, PW, 19);
    return 19;
}

static uint8_t txb[8192]; static int txn;
static void pump(void) { int n; while ((n = sbx_wl_tx(txb + txn, 97)) > 0) txn += n; }
static void feed(const char *s) { sbx_wl_rx((const uint8_t *)s, (int)strlen(s)); pump(); }

static int write_msg(uint8_t *buf, int cap, const char *mid, const char *subject, const char *body)
{
    if (sbx_wl_msg_begin(buf, cap, mid, 2026, 12, 21, 17, 30, "W1BAW", subject, "W1BAW")) return -1;
    if (sbx_wl_msg_to("N0GATE")) return -1;
    if (sbx_wl_msg_body((const uint8_t *)body, (int)strlen(body))) return -1;
    return sbx_wl_msg_finish();
}

static uint8_t ents[16 * SBX_WLBOX_ENTRY_BYTES];
static uint8_t cbuf[8192], obuf[8192];

int main(void)
{
    struct sbx_wlbox_fs_ops fs = { 0, f_read, f_write, f_size, f_remove };
    struct sbx_wlbox_report rep;
    if (sbx_wlbox_use(1) != SBX_WLBOX_E_NONE) return 1;          /* not mounted */
    if (sbx_wlbox_mount(&fs, ents, sizeof ents, &rep) != 16 || !rep.fresh) return 2;
    sbx_wlbox_set_password(pw, 0);

    uint8_t m[2048];
    int n = write_msg(m, sizeof m, "CBOX00000001", "//WL2K P/Water", "Need water at site 12.\r\n");
    int up = sbx_wlbox_add(m, n, SBX_WLBOX_OUTBOX, cbuf, sizeof cbuf);
    if (up < 0) return 3;
    if (sbx_wlbox_add(m, n, SBX_WLBOX_OUTBOX, cbuf, sizeof cbuf) != SBX_WLBOX_E_DUPLICATE) return 4;
    n = write_msg(m, sizeof m, "CBOX00000002", "Draft", "Not yet.\r\n");
    int dr = sbx_wlbox_add(m, n, SBX_WLBOX_DRAFT, cbuf, sizeof cbuf);
    if (dr < 0 || dr == up) return 5;
    struct sbx_wlbox_info inf;
    if (sbx_wlbox_info(up, &inf) != SBX_WLBOX_OUTBOX || strcmp(inf.subject, "//WL2K P/Water")
        || strcmp(inf.mid, "CBOX00000001") || inf.precedence != 2 || strcmp(inf.date, "2026/12/21 17:30")) return 6;
    if (sbx_wlbox_count(SBX_WLBOX_OUTBOX) != 1 || sbx_wlbox_outbox_slot(0) != up) return 7;

    /* a session on the mailbox: the outbox message goes up */
    if (sbx_wlbox_use(1)) return 8;
    if (sbx_wl_config(SBX_WL_CLIENT, "W1BAW", "N0GATE", "FN42", 100, 0)) return 9;
    sbx_wl_start(1000);
    feed("[WL2K-5.0-B2FWIHJM$]\r;PQ: 23753528\rCMS>\r");
    if (asked != 1 || sbx_wl_state() != 2) { printf("FAIL wlbox: state %d asked %d\n", sbx_wl_state(), asked); return 10; }
    if (memmem(txb, (size_t)txn, PW, 19)) return 11;
    if (!memmem(txb, (size_t)txn, "FC EM CBOX00000001 ", 19)) return 12;
    txn = 0;
    feed("FS +\r");
    if (txb[0] != 1) return 13;
    txn = 0;

    /* the gateway's turn: one message for us, built here as a gateway would */
    static uint8_t down[2048], downc[4096];
    int dn = 0;
    if (sbx_wl_msg_begin(down, sizeof down, "CBOXDOWN0001", 2026, 12, 21, 18, 0, "N0GATE", "Road report", "N0GATE")) return 14;
    sbx_wl_msg_to("W1BAW");
    const char *body = "Route 1 open, bridge closed.\r\n";
    sbx_wl_msg_body((const uint8_t *)body, (int)strlen(body));
    dn = sbx_wl_msg_finish();
    int dc = sbx_wl_compress(down, dn, downc, sizeof downc);
    if (dn <= 0 || dc <= 6) return 15;
    char prop[80], line[120];
    snprintf(prop, sizeof prop, "FC EM CBOXDOWN0001 %d %d 0", dn, dc);
    unsigned s = 13;
    for (const char *p = prop; *p; p++) s += (unsigned char)*p;
    snprintf(line, sizeof line, "%s\rF> %02X\r", prop, (256 - s % 256) % 256);
    feed(line);
    if (txn != 5 || memcmp(txb, "FS +\r", 5)) return 16;
    if (sbx_wlbox_count(SBX_WLBOX_SENT) != 1) return 17;              /* confirmed by the turnover */
    txn = 0;
    static uint8_t frame[4200];
    int f = 0; uint8_t sum = 0;
    frame[f++] = 1; frame[f++] = 5;
    memcpy(frame + f, "Rd\0" "0\0", 5); f += 5;
    for (int at = 0; at < dc; at += 250) {
        int k = dc - at < 250 ? dc - at : 250;
        frame[f++] = 2; frame[f++] = (uint8_t)k;
        memcpy(frame + f, downc + at, (size_t)k); f += k;
        for (int j = 0; j < k; j++) sum += downc[at + j];
    }
    frame[f++] = 4; frame[f++] = (uint8_t)(0 - sum);
    sbx_wl_rx(frame, f); pump();
    feed("FQ\r");
    if (sbx_wl_state() != 6) return 18;
    char mid[13]; int err, k, got = 0;
    while ((k = sbx_wl_event(mid, &err)))
        if (k == SBX_WL_EV_RECEIVED && !strcmp(mid, "CBOXDOWN0001")) got++;
    if (got != 1) return 19;

    int in = sbx_wlbox_find("CBOXDOWN0001");
    if (in < 0 || sbx_wlbox_info(in, &inf) != SBX_WLBOX_UNREAD || inf.summarized) return 20;
    if (sbx_wlbox_summarize(in, cbuf, sizeof cbuf, obuf, sizeof obuf)) return 21;
    if (sbx_wlbox_info(in, &inf) != SBX_WLBOX_UNREAD || strcmp(inf.subject, "Road report") || strcmp(inf.from, "N0GATE")) return 22;
    int rl = sbx_wlbox_read(in, cbuf, sizeof cbuf, obuf, sizeof obuf);
    if (rl != dn || memcmp(obuf, down, (size_t)dn)) return 23;
    if (sbx_wlbox_read(in, cbuf, sizeof cbuf, obuf, 10) != SBX_WLBOX_E_TOO_BIG) return 24;
    if (sbx_wlbox_set_read(in, 1) || sbx_wlbox_set_outbox(dr, 1)) return 25;

    /* the password is nowhere on the card */
    for (int i = 0; i < NF; i++)
        if (card[i].used && memmem(card[i].d, (size_t)card[i].len, PW, 19)) return 26;

    /* remount: the same mailbox */
    sbx_wlbox_unmount();
    if (sbx_wlbox_count(SBX_WLBOX_READ) != SBX_WLBOX_E_NONE) return 27;
    memset(ents, 0xA5, sizeof ents);
    if (sbx_wlbox_mount(&fs, ents, sizeof ents, &rep) != 16 || rep.fresh || rep.damaged || rep.orphans) return 28;
    if (sbx_wlbox_count(SBX_WLBOX_READ) != 1 || sbx_wlbox_count(SBX_WLBOX_SENT) != 1 || sbx_wlbox_count(SBX_WLBOX_OUTBOX) != 1) return 29;
    if (sbx_wlbox_delete(in) || sbx_wlbox_find("CBOXDOWN0001") >= 0) return 30;
    if (find("INDEX.A") < 0 && find("INDEX.B") < 0) return 31;
    /* too little RAM lent for what the card holds */
    sbx_wlbox_unmount();
    if (sbx_wlbox_mount(&fs, ents, SBX_WLBOX_ENTRY_BYTES, &rep) != SBX_WLBOX_E_CAPACITY) return 32;
    printf("PASS wlbox: outbox sent, inbox received and read, remount kept it, password never on the card\n");
    return 0;
}
