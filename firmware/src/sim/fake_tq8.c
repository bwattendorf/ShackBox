/* The simulator's stand-in for the tq8 C interface (crates/shackbox-ffi,
 * shackbox_tq8.h). The simulator does not link the Rust tq8 library -- the
 * real crypto, the PKCS #12 reader and the seal -- so this fakes just enough
 * for the LOG SEND screens to walk end to end for the screenshots
 * (docs/LOGGING_DESIGN.md B5.4), with a MADE-UP certificate and no crypto.
 *
 * It must NEVER be part of a radio build: it does no real reading or sealing,
 * so a radio linking it would "load" a certificate that is not real. The
 * radio links the Rust library instead. tools/test_fake_tq8_guard.py fails if
 * fake_tq8.c appears in any radio source list (src/Makefile, apps/pages.mk).
 *
 * The fake .p12 the simulator feeds starts with the tag "SBXFAKEP12"; a few
 * other tags stand in for the wrong-file kinds so the "not the right file"
 * message can be shown. The only password it accepts is "Test/1234". */
#if !SIM
#error "sim/fake_tq8.c is the simulator's: never in a radio build"
#endif
#include <string.h>
#include "kit_random.h"
#include "shackbox_logj.h"
#include "shackbox_tq8.h"

/* a deterministic "random" source so the sim's seal is repeatable, in the
 * place of kit_wifi.c's (kit_random.h: two of them do not link) */
int kit_random_source(uint8_t *out, int n, uint32_t ms)
{
    static uint8_t ctr = 1;
    int i;

    (void)ms;
    for (i = 0; i < n; i++)
        out[i] = (uint8_t)(ctr++ ^ 0xA5);
    return KIT_RANDOM_OK;
}

static int tagged(const uint8_t *p, int len, const char *tag)
{
    int n = (int)strlen(tag);
    return len >= n && memcmp(p, tag, (size_t)n) == 0;
}

int sbx_tq8_file_kind(const uint8_t *p, int len)
{
    if (!p || len < 0)
        return -1;
    if (tagged(p, len, "SBXFAKEP12"))
        return SBX_TQ8_KIND_P12;
    if (tagged(p, len, "SBXTQ6"))
        return SBX_TQ8_KIND_TQ6;
    if (tagged(p, len, "SBXTQ5"))
        return SBX_TQ8_KIND_TQ5;
    if (tagged(p, len, "SBXGZIP") || (len >= 2 && p[0] == 0x1f && p[1] == 0x8b))
        return SBX_TQ8_KIND_GZIP;
    if (tagged(p, len, "-----BEGIN") || tagged(p, len, "SBXPEM"))
        return SBX_TQ8_KIND_PEM;
    return SBX_TQ8_KIND_UNKNOWN;
}

int sbx_tq8_p12_password_state(const uint8_t *p, int len, sbx_tq8_go go, void *ctx)
{
    (void)go, (void)ctx;
    if (!p || len < 0)
        return -1;
    if (tagged(p, len, "SBXFAKEP12NOPASS"))
        return SBX_TQ8_PW_NONE;
    return SBX_TQ8_PW_NEEDED;
}

static void fill(sbx_tq8_cert_info *out, int test)
{
    const char *cn = test ? "Some other CA" : "Logbook of the World Production CA", *org = test ? "" : "American Radio Relay League";
    unsigned i;

    memset(out, 0, sizeof *out);
    memcpy(out->call, "Q0ABC", 5);
    out->call_len = 5;
    out->dxcc = 291;
    out->not_before_y = 2026; out->not_before_m = 3; out->not_before_d = 14;
    out->not_after_y = 2029; out->not_after_m = 3; out->not_after_d = 14;
    out->qso_from_y = 2009; out->qso_from_m = 5; out->qso_from_d = 1;
    /* qso_to left 0: open */
    out->serial[0] = 0x01; out->serial[1] = 0xE2; out->serial[2] = 0x40; out->serial_len = 3;
    for (i = 0; cn[i] && i < sizeof out->issuer; i++)
        out->issuer[i] = (uint8_t)cn[i];
    out->issuer_len = i;
    for (i = 0; org[i] && i < sizeof out->issuer_org; i++)
        out->issuer_org[i] = (uint8_t)org[i];
    out->issuer_org_len = i;
}

int sbx_tq8_p12_info(const uint8_t *p12, int p12_len, const uint8_t *pass, int pass_len,
                     sbx_tq8_cert_info *out, sbx_tq8_go go, void *ctx)
{
    /* a file with "TEST" in it: one whose issuer does not name the ARRL */
    int test = p12 && p12_len > 10 && !memcmp(p12 + p12_len - 4, "TEST", 4);

    (void)go, (void)ctx;
    if (!p12 || p12_len < 0 || !out)
        return -1;
    if (sbx_tq8_file_kind(p12, p12_len) != SBX_TQ8_KIND_P12)
        return -2;                      /* not a p12 */
    /* the second one can be typed on the radio's keys */
    if (!(pass_len == 9 && pass && memcmp(pass, "Test/1234", 9) == 0))
        return -3;                      /* a "wrong password" for the sim */

    fill(out, test);
    return 0;
}

/* a made-up public certificate DER for the sim (never a radio build): the
 * sender needs the DER for the .tq8 tCERT record (B4.2); here it is a short
 * fixed blob so the LOAD flow can store a Cn.DER and the screens can walk. */
int sbx_tq8_p12_cert_der(const uint8_t *p12, int p12_len, const uint8_t *pass,
                         int pass_len, uint8_t *out, int out_cap, sbx_tq8_go go, void *ctx)
{
    static const uint8_t der[] = {
        0x30, 0x82, 0x00, 0x10, 'S', 'B', 'X', 'F', 'A', 'K', 'E', 'C',
        'E', 'R', 'T', 0x00
    };

    (void)go, (void)ctx;
    if (!p12 || p12_len < 0 || !out || out_cap < 0)
        return -1;
    if (sbx_tq8_file_kind(p12, p12_len) != SBX_TQ8_KIND_P12)
        return -2;
    if (!(pass_len == 9 && pass && memcmp(pass, "Test/1234", 9) == 0))
        return -3;
    if ((int)sizeof der > out_cap)
        return -4;
    memcpy(out, der, sizeof der);
    if (p12_len > 10 && !memcmp(p12 + p12_len - 4, "TEST", 4))
        out[sizeof der - 1] = 1;        /* as in sbx_tq8_p12_info */
    return (int)sizeof der;
}

int sbx_tq8_cert_info_der(const uint8_t *der, int der_len, sbx_tq8_cert_info *out)
{
    if (!der || der_len != 16 || !out || memcmp(der + 4, "SBXFAKECERT", 11))
        return -2;
    fill(out, der[15]);
    return 0;
}

int sbx_tq8_file_cert(const uint8_t *file, int file_len, uint8_t *text, int text_cap, uint8_t *out, int out_cap)
{
    (void)file, (void)file_len, (void)text, (void)text_cap, (void)out, (void)out_cap;
    return -1;                          /* it signs none */
}

size_t sbx_tq8_sealed_len(size_t plain_len)
{
    return plain_len + 64;              /* the real one's header + MAC, roughly */
}

static int fake_seal(const uint8_t *key, int key_len, uint8_t *out, int out_cap)
{
    int n = key_len + 64;

    if (out_cap < n)
        return -20;
    memset(out, 0, (size_t)n);
    memcpy(out, "SBXKSIM\0", 8);          /* the real one's magic: cert_store_card.c looks at it */
    if (key_len > 0 && key)
        memcpy(out + 8, key, (size_t)(key_len < out_cap - 8 ? key_len : out_cap - 8));
    return n;
}

int sbx_tq8_seal(const uint8_t *plain, int plain_len, const uint8_t *pass, int pass_len,
                 uint32_t rounds, const uint8_t *salt, const uint8_t *iv,
                 uint8_t *out, int out_cap)
{
    (void)pass; (void)pass_len; (void)rounds; (void)salt; (void)iv;
    return fake_seal(plain, plain_len, out, out_cap);
}

int sbx_tq8_seal_while(const uint8_t *plain, int plain_len, const uint8_t *pass, int pass_len,
                       uint32_t rounds, const uint8_t *salt, const uint8_t *iv,
                       uint8_t *out, int out_cap, sbx_tq8_go go, void *ctx)
{
    (void)go, (void)ctx;
    return sbx_tq8_seal(plain, plain_len, pass, pass_len, rounds, salt, iv, out, out_cap);
}

int sbx_tq8_p12_seal(const uint8_t *p12, int p12_len,
                     const uint8_t *file_pass, int file_pass_len,
                     const uint8_t *seal_pass, int seal_pass_len,
                     uint32_t rounds, const uint8_t *salt, const uint8_t *iv,
                     uint8_t *out, int out_cap, sbx_tq8_go go, void *ctx)
{
    static const uint8_t fake_key[128] = { 0x30, 0x82 };    /* a stand-in key DER */

    (void)go, (void)ctx;
    (void)file_pass; (void)file_pass_len; (void)seal_pass; (void)seal_pass_len;
    (void)rounds; (void)salt; (void)iv;
    if (sbx_tq8_file_kind(p12, p12_len) != SBX_TQ8_KIND_P12)
        return -2;
    return fake_seal(fake_key, (int)sizeof fake_key, out, out_cap);
}

int sbx_tq8_open_seal(const uint8_t *sealed, int sealed_len, const uint8_t *pass, int pass_len,
                      uint8_t *out, int out_cap, sbx_tq8_go go, void *ctx)
{
    int n;

    (void)go, (void)ctx;
    (void)pass; (void)pass_len;
    if (!sealed || sealed_len < 8 || memcmp(sealed, "SBXKSIM\0", 8) != 0)
        return -21;
    n = sealed_len - 64;
    if (n < 0 || n > out_cap)
        return -22;
    memcpy(out, sealed + 8, (size_t)n);
    return n;
}

/* ---- the sending's: the simulator has no Wi-Fi, so nothing of it is ever
 * sent; logsend_run.c only has to link ---- */

uint32_t sbx_logj_crc32(const uint8_t *data, uint32_t len)
{
    (void)data, (void)len;
    return 1;
}

int sbx_logj_lotw_mode(const char *mode, const char *submode, uint8_t *out, uint32_t cap)
{
    (void)mode, (void)submode, (void)out, (void)cap;
    return -1;
}

int sbx_logj_lotw_sat_ok(const char *prop, const char *sat_name)
{
    (void)prop, (void)sat_name;
    return 1;
}

int sbx_tq8_build_lotw(const uint8_t *key_der, int key_der_len, const uint8_t *cert_der, int cert_der_len,
                       const uint8_t *ident, int ident_len, const sbx_tq8_item *items, int n_items, int32_t *outcomes,
                       uint8_t *out, int out_cap, int *out_len, int (*go)(void *ctx, int done), void *ctx)
{
    (void)key_der, (void)key_der_len, (void)cert_der, (void)cert_der_len, (void)ident, (void)ident_len, (void)items;
    (void)n_items, (void)outcomes, (void)out, (void)out_cap, (void)out_len, (void)go, (void)ctx;
    return -1;
}

int sbx_tq8_multipart(const uint8_t *boundary, int boundary_len, const uint8_t *filename, int filename_len,
                      const uint8_t *content, int content_len, uint8_t *out, int out_cap)
{
    (void)boundary, (void)boundary_len, (void)filename, (void)filename_len, (void)content, (void)content_len;
    (void)out, (void)out_cap;
    return -1;
}

int sbx_tq8_content_type(const uint8_t *boundary, int boundary_len, uint8_t *out, int out_cap)
{
    (void)boundary, (void)boundary_len, (void)out, (void)out_cap;
    return -1;
}

int sbx_tq8_upload_reply(const uint8_t *html, int html_len, uint8_t *msg, int msg_cap, int *msg_len)
{
    (void)html, (void)html_len, (void)msg, (void)msg_cap, (void)msg_len;
    return SBX_TQ8_UPL_NONE;
}
