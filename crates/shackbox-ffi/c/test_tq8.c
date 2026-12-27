/* C test for the ARRL logbook signer interface (works with LoTW).
 * Build and run from this directory:
 *   make -C crates/shackbox-ffi/c test_tq8 && ./test_tq8
 * Made-up data only (Q1ABC). Never uploads.
 */
#include "../include/shackbox_tq8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int fail = 0;
#define CHECK(c, msg) do { if (!(c)) { printf("FAIL: %s\n", msg); fail++; } } while (0)

static uint8_t *read_file(const char *path, long *len) {
    FILE *f = fopen(path, "rb");
    if (!f) return NULL;
    fseek(f, 0, SEEK_END);
    long n = ftell(f);
    fseek(f, 0, SEEK_SET);
    uint8_t *buf = (uint8_t *)malloc(n > 0 ? n : 1);
    if (buf && n > 0) { if (fread(buf, 1, n, f) != (size_t)n) { free(buf); buf = NULL; } }
    fclose(f);
    if (buf) *len = n;
    return buf;
}

static int stop_at_2(void *ctx, int done)
{
    (void)done;
    return ++*(int *)ctx < 2;
}

int main(void) {
    /* --- file kind, from in-code bytes (no files needed) --- */
    const uint8_t gz[] = {0x1f, 0x8b, 0x08, 0x00};
    CHECK(sbx_tq8_file_kind(gz, sizeof gz) == SBX_TQ8_KIND_GZIP, "gzip kind");
    const char *pem = "-----BEGIN CERTIFICATE-----\nabc\n";
    CHECK(sbx_tq8_file_kind((const uint8_t *)pem, (int)strlen(pem)) == SBX_TQ8_KIND_PEM, "pem kind");
    const char *crq = "junk <TQSL_CRQ> more";
    CHECK(sbx_tq8_file_kind((const uint8_t *)crq, (int)strlen(crq)) == SBX_TQ8_KIND_TQ5, "tq5 kind");
    const char *crt = "head <TQSL_CERT> tail";
    CHECK(sbx_tq8_file_kind((const uint8_t *)crt, (int)strlen(crt)) == SBX_TQ8_KIND_TQ6, "tq6 kind");
    const char *rnd = "just some text";
    CHECK(sbx_tq8_file_kind((const uint8_t *)rnd, (int)strlen(rnd)) == SBX_TQ8_KIND_UNKNOWN, "unknown kind");
    CHECK(sbx_tq8_file_kind(NULL, 5) == -1, "null refused");

    /* --- sealed store round trip (stateless, no files) --- */
    const uint8_t plain[] = "stand-in PKCS8 private key bytes - keep secret";
    const uint8_t pass[] = "four random words battery staple 73";
    uint8_t salt[16], iv[16];
    for (int i = 0; i < 16; i++) { salt[i] = (uint8_t)(i + 1); iv[i] = (uint8_t)(0x40 + i); }

    size_t cap = sbx_tq8_sealed_len(sizeof plain - 1);
    uint8_t *sealed = (uint8_t *)malloc(cap + 16);
    int n = sbx_tq8_seal(plain, (int)(sizeof plain - 1),
                         pass, (int)(sizeof pass - 1),
                         50000, salt, iv, sealed, (int)(cap + 16));
    CHECK(n > 0, "seal returns a length");
    CHECK((size_t)n == cap, "seal length matches sbx_tq8_sealed_len");

    uint8_t out[256];
    int m = sbx_tq8_open_seal(sealed, n, pass, (int)(sizeof pass - 1), out, sizeof out, 0, 0);
    CHECK(m == (int)(sizeof plain - 1), "open returns the key length");
    CHECK(m > 0 && memcmp(out, plain, (size_t)m) == 0, "open recovers the key");

    /* The key must not appear in the sealed bytes. */
    int leaked = 0;
    for (int i = 0; i + (int)(sizeof plain - 1) <= n; i++)
        if (memcmp(sealed + i, plain, sizeof plain - 1) == 0) leaked = 1;
    CHECK(!leaked, "sealed file does not contain the key");

    /* A wrong passphrase is refused (a negative error code). */
    const uint8_t wrong[] = "a different passphrase";
    int r = sbx_tq8_open_seal(sealed, n, wrong, (int)(sizeof wrong - 1), out, sizeof out, 0, 0);
    CHECK(r < 0, "wrong passphrase refused");

    /* Rounds below the floor are refused. */
    int low = sbx_tq8_seal(plain, (int)(sizeof plain - 1), pass, (int)(sizeof pass - 1),
                           100, salt, iv, sealed, (int)(cap + 16));
    CHECK(low < 0, "rounds below the floor refused");

    /* The stoppable one: the same bytes, and none when it is stopped. */
    uint8_t *again = (uint8_t *)calloc(1, cap + 16);
    int asked = 0;
    CHECK(sbx_tq8_seal_while(plain, (int)(sizeof plain - 1), pass, (int)(sizeof pass - 1), 50000, salt, iv,
                             again, (int)(cap + 16), stop_at_2, &asked) == SBX_TQ8_STOPPED, "stopped in its rounds");
    CHECK(asked == 2 && again[0] == 0 && memcmp(again, again + 1, cap) == 0, "nothing written then");
    CHECK(sbx_tq8_seal_while(plain, (int)(sizeof plain - 1), pass, (int)(sizeof pass - 1), 50000, salt, iv,
                             again, (int)(cap + 16), 0, 0) == n && memcmp(again, sealed, (size_t)n) == 0,
          "with nobody to stop it, as sbx_tq8_seal");
    free(again);
    free(sealed);

    /* --- optional: the made-up .p12, if the test data is reachable --- */
    long plen = 0;
    uint8_t *p12 = read_file("../../../tools/shackbox-tq8/testdata/q1abc_sha256.p12", &plen);
    if (p12) {
        CHECK(sbx_tq8_file_kind(p12, (int)plen) == SBX_TQ8_KIND_P12, "p12 kind");
        CHECK(sbx_tq8_p12_password_state(p12, (int)plen, 0, 0) == SBX_TQ8_PW_NEEDED, "p12 needs a password");
        sbx_tq8_cert_info info;
        const uint8_t pw[] = "rhodeisland73";
        int rc = sbx_tq8_p12_info(p12, (int)plen, pw, (int)(sizeof pw - 1), &info, 0, 0);
        CHECK(rc == 0, "p12 info ok");
        CHECK(info.call_len == 5 && memcmp(info.call, "Q1ABC", 5) == 0, "p12 call is Q1ABC");
        CHECK(info.dxcc == 291, "p12 dxcc is 291");
        /* wrong password refused */
        const uint8_t bad[] = "nope";
        CHECK(sbx_tq8_p12_info(p12, (int)plen, bad, (int)(sizeof bad - 1), &info, 0, 0) < 0,
              "wrong p12 password refused");
        free(p12);
    } else {
        printf("note: test data not reachable from here; skipped the .p12 checks\n");
    }

    printf(fail ? "test_tq8: %d FAILED\n" : "test_tq8: all passed\n", fail);
    return fail ? 1 : 0;
}
