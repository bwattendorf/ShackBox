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
 * message can be shown. The only password it accepts is "test1234". */
#if !SIM
#error "sim/fake_tq8.c is the simulator's: never in a radio build"
#endif
#include <string.h>
#include "kit_random.h"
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

int sbx_tq8_p12_password_state(const uint8_t *p, int len)
{
    if (!p || len < 0)
        return -1;
    if (tagged(p, len, "SBXFAKEP12NOPASS"))
        return SBX_TQ8_PW_NONE;
    return SBX_TQ8_PW_NEEDED;
}

int sbx_tq8_p12_info(const uint8_t *p12, int p12_len, const uint8_t *pass, int pass_len,
                     sbx_tq8_cert_info *out)
{
    const char *cn = "ARRL Logbook of the World";
    unsigned i;

    if (!p12 || p12_len < 0 || !out)
        return -1;
    if (sbx_tq8_file_kind(p12, p12_len) != SBX_TQ8_KIND_P12)
        return -2;                      /* not a p12 */
    /* the second one can be typed on the radio's keys */
    if (!(pass_len == 8 && pass && (memcmp(pass, "test1234", 8) == 0 || memcmp(pass, "TEST1234", 8) == 0)))
        return -3;                      /* a "wrong password" for the sim */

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
    return 0;
}

/* a made-up public certificate DER for the sim (never a radio build): the
 * sender needs the DER for the .tq8 tCERT record (B4.2); here it is a short
 * fixed blob so the LOAD flow can store a Cn.DER and the screens can walk. */
int sbx_tq8_p12_cert_der(const uint8_t *p12, int p12_len, const uint8_t *pass,
                         int pass_len, uint8_t *out, int out_cap)
{
    static const uint8_t der[] = {
        0x30, 0x82, 0x00, 0x10, 'S', 'B', 'X', 'F', 'A', 'K', 'E', 'C',
        'E', 'R', 'T', 0x00
    };
    if (!p12 || p12_len < 0 || !out || out_cap < 0)
        return -1;
    if (sbx_tq8_file_kind(p12, p12_len) != SBX_TQ8_KIND_P12)
        return -2;
    if (!(pass_len == 8 && pass && (memcmp(pass, "test1234", 8) == 0 || memcmp(pass, "TEST1234", 8) == 0)))
        return -3;
    if ((int)sizeof der > out_cap)
        return -4;
    memcpy(out, der, sizeof der);
    return (int)sizeof der;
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

int sbx_tq8_p12_seal(const uint8_t *p12, int p12_len,
                     const uint8_t *file_pass, int file_pass_len,
                     const uint8_t *seal_pass, int seal_pass_len,
                     uint32_t rounds, const uint8_t *salt, const uint8_t *iv,
                     uint8_t *out, int out_cap)
{
    static const uint8_t fake_key[128] = { 0x30, 0x82 };    /* a stand-in key DER */

    (void)file_pass; (void)file_pass_len; (void)seal_pass; (void)seal_pass_len;
    (void)rounds; (void)salt; (void)iv;
    if (sbx_tq8_file_kind(p12, p12_len) != SBX_TQ8_KIND_P12)
        return -2;
    return fake_seal(fake_key, (int)sizeof fake_key, out, out_cap);
}

int sbx_tq8_open_seal(const uint8_t *sealed, int sealed_len, const uint8_t *pass, int pass_len,
                      uint8_t *out, int out_cap)
{
    int n;

    (void)pass; (void)pass_len;
    if (!sealed || sealed_len < 8 || memcmp(sealed, "SBXKSIM\0", 8) != 0)
        return -21;
    n = sealed_len - 64;
    if (n < 0 || n > out_cap)
        return -22;
    memcpy(out, sealed + 8, (size_t)n);
    return n;
}
