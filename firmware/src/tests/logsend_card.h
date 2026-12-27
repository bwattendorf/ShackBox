/* For the tests of LOG SEND's sending on a real FAT card image with the
 * library's own PC build: the card, the log, the certificates (made up:
 * tools/shackbox-tq8/testdata) and a server that is not there: tcp_stream.h
 * stood in for, so no test can reach a real one. */
#ifndef LOGSEND_CARD_H
#define LOGSEND_CARD_H

/* lib.h stands for string.h here; it has not this one */
char *strstr(const char *a, const char *b);
#define STR1(x) #x
#define STR(x) STR1(x)

static uint8_t *image, *kept;
static long image_size;
static int writes, cut_at = -1;         /* the writes so far; from this one on none lands */
static int gone_out;                    /* the card is out, or the power off */
static int deaf;                        /* the card says yes to a sector of zeros and keeps what it had */

int sd_read(uint32_t s, uint32_t n, void *b)
{
    if (gone_out || (uint64_t)(s + n) * 512 > (uint64_t)image_size)
        return E_CARD;
    memcpy(b, image + (size_t)s * 512, n * 512);
    return 0;
}
static int nothing(const uint8_t *b)
{
    for (int i = 0; i < 512; i++)
        if (b[i])
            return 0;
    return 1;
}
int sd_write(uint32_t s, uint32_t n, const void *b)
{
    if (gone_out || (uint64_t)(s + n) * 512 > (uint64_t)image_size)
        return E_CARD;
    for (uint32_t i = 0; i < n; i++) {
        if (cut_at >= 0 && writes >= cut_at) {
            gone_out = 1;
            return E_CARD;
        }
        writes++;
        if (deaf && nothing((const uint8_t *)b + i * 512))
            continue;
        memcpy(image + (size_t)(s + i) * 512, (const uint8_t *)b + i * 512, 512);
    }
    return 0;
}

static void card_on(void)
{
    gone_out = 0;
    cut_at = -1;
    dirty = cache_valid = 0;            /* fat.c begins anew */
    CHECK_EQ(fat_mount(), 0);
}

static int card_make(const char *type, int kb)
{
    char cmd[120];
    uint32_t dir;
    FILE *f;

    snprintf(cmd, sizeof cmd, "rm -f lsend.img; mkfs.vfat -C %s lsend.img %d >/dev/null", type, kb);
    if (system(cmd) || !(f = fopen("lsend.img", "rb")))
        return 0;
    fseek(f, 0, SEEK_END);
    image_size = ftell(f);
    rewind(f);
    image = realloc(image, (size_t)image_size);
    kept = realloc(kept, (size_t)image_size);
    image_size = (long)fread(image, 1, (size_t)image_size, f);
    fclose(f);
    remove("lsend.img");
    card_on();
    CHECK_EQ(fat_mkdir(0, "IC-705", 0x5D97, 0, &dir), 0);
    card_on();
    ic705_dir = dir;
    CHECK_EQ(sdp_start(), 0);
    return 1;
}

static int card_fsck(void)
{
    FILE *f = fopen("lsend.img", "wb");
    int r;

    fwrite(image, 1, (size_t)image_size, f);
    fclose(f);
    r = system("fsck.fat -n lsend.img >lsend.out 2>&1 || { cat lsend.out; exit 1; }");
    remove("lsend.img");
    remove("lsend.out");
    return r == 0;
}

/* a file of BOOK, whole and NUL-ended; its size, -1 none */
static uint8_t text[400000] __attribute__((aligned(4)));
static int book_text(const char *name)
{
    uint32_t dir, cl, size;

    memset(text, 0, sizeof text);
    if (sdp_find(SDP_BOOK, name, &dir, &cl, &size))
        return -1;
    CHECK(size < sizeof text - 512);
    CHECK_EQ(size ? fat_load(cl, size, text, sizeof text) : 0, 0);
    text[size] = 0;
    return (int)size;
}

static void book_put(const char *name, const char *t, int n)
{
    uint32_t dir;

    CHECK_EQ(sdp_write_dir(SDP_BOOK, 0x5D97, 0, &dir), 0);
    memcpy(text, t, (size_t)n);
    CHECK_EQ(fat_done(fat_write(dir, name, text, (uint32_t)n, 0x5D97, 0)), 0);
}

/* ---- the log ---- */
static char adi[300000];
static int adi_n;
static struct sbx_logj_entry contact(uint32_t id, uint32_t rev, const char *call)
{
    struct sbx_logj_entry e;

    memset(&e, 0, sizeof e);
    e.call = call;
    e.date = 20261225;
    e.time = 180500;
    e.freq_hz = 14074000;
    e.mode = "FT8";
    e.station_callsign = "Q1ABC";
    e.my_gridsquare = "FN42ab";
    e.my_state = "MA";
    e.tsrc = 'G';
    e.id = id;
    e.rev = rev;
    return e;
}
static void logged(const struct sbx_logj_entry *e)
{
    int n = sbx_logj_write(e, (uint8_t *)adi + adi_n, (uint32_t)(sizeof adi - (size_t)adi_n));

    CHECK(n > 0);
    adi_n += n;
}

/* ---- a certificate, sealed as the radio does ---- */
#define PHRASE "four random words battery staple"
static void read_testdata(const char *name, uint8_t *to, int cap, int *n)
{
    char path[400];
    FILE *f;

    snprintf(path, sizeof path, "%s/%s", STR(TQ8_TESTDATA), name);
    f = fopen(path, "rb");
    CHECK(f != 0);
    *n = f ? (int)fread(to, 1, (size_t)cap, f) : 0;
    if (f)
        fclose(f);
}
static uint32_t seal_rounds = 50000;
static int cert_load(const char *p12, const char *call, const char *place, int with_der)
{
    static uint8_t file[8192], sealed[2048], der_[2048];
    struct cert_io io;
    struct cert_rec r;
    int n, k, d, slot;

    read_testdata(p12, file, sizeof file, &n);
    k = sbx_tq8_p12_seal(file, n, (const uint8_t *)"rhodeisland73", 13, (const uint8_t *)PHRASE, sizeof PHRASE - 1, seal_rounds,
                         (const uint8_t *)"0123456789abcdef", (const uint8_t *)"fedcba9876543210", sealed, sizeof sealed, 0, 0);
    CHECK(k > 0);
    d = sbx_tq8_p12_cert_der(file, n, (const uint8_t *)"rhodeisland73", 13, der_, sizeof der_, 0, 0);
    CHECK(d > 0);
    memset(&r, 0, sizeof r);
    CHECK_EQ(logsend_read_fields(file, (uint32_t)n, "rhodeisland73", place, &r), 0);
    CHECK_STR((char *)r.f.call, call);
    cert_store_card_io(&io);
    slot = cert_store_add(&io, &r, der_, with_der ? (uint32_t)d : 0, sealed, (uint32_t)k);
    CHECK(slot >= 0);
    return slot;
}

/* ---- the server that is not there (tcp_stream.h) ---- */
#define PAGE(upl, words) "HTTP/1.1 200 OK\r\nContent-Type: text/html\r\n\r\n<HTML><!-- .UPL. " upl \
                         " -->\r\n<!-- .UPLMESSAGE. " words " -->\r\n</HTML>\r\n"
#define YES PAGE("accepted", "File queued for processing")
#define NO  PAGE("rejected", "Certificate not known here")
static struct {
    enum tcp_stream_state goes;         /* what opening it comes to */
    int checked;                        /* the module knew the server's certificate */
    const char *answer;                 /* 0: none, the line goes dead */
    int take;                           /* it breaks after so many bytes; 0 not */
    int dead_at;                        /* no answer at that opening (1 the first); 0 none */
    int slack;                          /* it opens all the same when it was not checked */
    int stop_after;                     /* the operator's STOP after so many; 0 not */
    void (*on_byte)(void);              /* at its first byte */
    /* what it saw */
    int opened, secure, sent, open, port;
    uint32_t utc;
    char host[64];
    uint8_t got[200000];
    int read;
} srv;
static uint8_t wire[4000000];           /* all that ever went out, of all tests */
static size_t wire_n;

int tcp_stream_open(const char *host, uint16_t port, int secure, uint32_t t)
{
    CHECK(!srv.open);
    CHECK_EQ(secure, TCP_STREAM_TLS);   /* nothing else is ever asked for */
    srv.open = 1;
    if (++srv.opened == srv.dead_at)
        srv.answer = 0;
    else if (srv.dead_at)
        srv.answer = srv.opened < srv.dead_at ? srv.answer : YES;
    srv.secure = secure;
    srv.port = port;
    srv.utc = t;
    srv.sent = srv.read = 0;
    snprintf(srv.host, sizeof srv.host, "%s", host);
    return 0;
}
int tcp_stream_checked(void) { return srv.checked; }
/* the module's code for it, and its root certificates (test_tls_roots has
 * the real table of the codes) */
#include "kit_wifi.h"
static struct { int err; const char *ca; struct kit_roots roots; } mod;
void kit_roots_get(struct kit_roots *out) { *out = mod.roots; }
const char *tcp_stream_ca(void) { return mod.ca; }
enum tcp_stream_cert tcp_stream_cert(int err)
{
    return err == -453 ? TCPS_CERT_NO_ROOT : err == -454 ? TCPS_CERT_FILE : err == -468 ? TCPS_CERT_LIST :
           err == -688 ? TCPS_CERT_SIGNER : err == -461 ? TCPS_CERT_DATE : err == -722 ? TCPS_CERT_NAME :
           err == -467 ? TCPS_CERT_REVOKED : err == -462 ? TCPS_CERT_OTHER : TCPS_CERT_NONE;
}
static int srv_broken(void) { return srv.take && srv.sent >= srv.take; }
enum tcp_stream_state tcp_stream_state(int *err)
{
    if (err)
        *err = mod.err;
    if (!srv.open)
        return TCPS_IDLE;
    if (srv.goes == TCPS_OPEN && !srv.slack && !srv.checked && srv.secure == TCP_STREAM_TLS)
        return TCPS_NOT_VERIFIED;       /* as the real one: closed before a byte */
    if (srv_broken())
        return TCPS_BROKEN;
    if (srv.answer && srv.read && srv.read == (int)strlen(srv.answer))
        return TCPS_CLOSED;
    return srv.goes;
}
int tcp_stream_write(const uint8_t *d, int n)
{
    CHECK(srv.open);
    CHECK(srv.checked && srv.secure == TCP_STREAM_TLS);     /* no byte to a server not checked, ever */
    if (!srv.sent && srv.on_byte)
        srv.on_byte();
    n = n > 700 ? 700 : n;
    CHECK(srv.sent + n < (int)sizeof srv.got && wire_n + (size_t)n < sizeof wire);
    memcpy(srv.got + srv.sent, d, (size_t)n);
    memcpy(wire + wire_n, d, (size_t)n);
    srv.sent += n;
    wire_n += (size_t)n;
    if (srv.stop_after && srv.sent >= srv.stop_after)
        ls_run_stop();
    return n;
}
int tcp_stream_read(uint8_t *out, int cap)
{
    int n = srv.answer ? (int)strlen(srv.answer) - srv.read : 0;

    if (srv_broken())
        return 0;
    n = n > 37 ? 37 : n;
    n = n > cap ? cap : n;
    memcpy(out, srv.answer + srv.read, (size_t)n);
    srv.read += n;
    return n;
}
int tcp_stream_unsent(void) { return 0; }
void tcp_stream_close(void) { srv.open = 0; }

#endif
