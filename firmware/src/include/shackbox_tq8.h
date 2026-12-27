/* C interface for the ARRL logbook signer (works with LoTW).
 *
 * The Rust `tq8` crate does the crypto and the file formats; this header
 * is what the firmware's C calls. Integers and pointers only (no float by
 * value). See crates/shackbox-ffi/src/tq8_if.rs and docs/LOGGING_DESIGN.md
 * B4, B5. Error codes are the negative numbers of tq8::Error.
 *
 * "tq8" is the crate's name; it never uses the ARRL's marks (TQSL's
 * licence asks that of a derived product). "Works with LoTW" is a plain
 * description only.
 */
#ifndef SHACKBOX_TQ8_H
#define SHACKBOX_TQ8_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* File-kind codes from sbx_tq8_file_kind. */
#define SBX_TQ8_KIND_P12     0
#define SBX_TQ8_KIND_TQ6     1
#define SBX_TQ8_KIND_TQ5     2
#define SBX_TQ8_KIND_GZIP    3
#define SBX_TQ8_KIND_PEM     4
#define SBX_TQ8_KIND_UNKNOWN 5

/* Password-state codes from sbx_tq8_p12_password_state. */
#define SBX_TQ8_PW_NEEDED 0
#define SBX_TQ8_PW_NONE   1

/* Name a file by content: a SBX_TQ8_KIND_* value, or -1 for bad args. */
int sbx_tq8_file_kind(const uint8_t *ptr, int len);

/* Asked by the long sums (a password's rounds), some thirty times a second
 * on the radio, with the caller's @ctx: 0 ends them, and the function gives
 * SBX_TQ8_STOPPED. Where one is asked for it may be 0: never stopped. */
typedef int (*sbx_tq8_go)(void *ctx, int done);
#define SBX_TQ8_STOPPED   (-18)
/* no certificate in the file (or not the one given) belongs to the key */
#define SBX_TQ8_NOT_KEYS  (-19)

/* Does a .p12 need a password? SBX_TQ8_PW_NEEDED, SBX_TQ8_PW_NONE, or a
 * negative error code (e.g. the old Apple Keychain format). */
int sbx_tq8_p12_password_state(const uint8_t *ptr, int len, sbx_tq8_go go, void *ctx);

/* A certificate's public fields. */
typedef struct {
    uint8_t  call[16];
    uint32_t call_len;
    int32_t  dxcc;          /* -1 if none */
    uint16_t not_before_y;
    uint8_t  not_before_m;
    uint8_t  not_before_d;
    uint16_t not_after_y;
    uint8_t  not_after_m;
    uint8_t  not_after_d;
    uint8_t  serial[32];
    uint32_t serial_len;
    /* the issuer common name (not NUL-ended; issuer_len bytes), so the caller
     * can tell the ARRL's CA from a test one (cert_issuer_is_arrl). A QSO
     * date with y == 0 is "open" (no start or no end). */
    uint8_t  issuer[64];
    uint32_t issuer_len;
    uint16_t qso_from_y;
    uint8_t  qso_from_m;
    uint8_t  qso_from_d;
    uint16_t qso_to_y;
    uint8_t  qso_to_m;
    uint8_t  qso_to_d;
    /* the issuer's organisation, as `issuer` above */
    uint8_t  issuer_org[64];
    uint32_t issuer_org_len;
} sbx_tq8_cert_info;

/* Open a .p12 with `pass` and fill `out` from the certificate of its
 * private key (a file may hold others: SBX_TQ8_NOT_KEYS if it has only
 * those). 0 on success, or a negative error code. The private key is never
 * exposed. Takes 25 kB of heap. */
int sbx_tq8_p12_info(const uint8_t *p12, int p12_len,
                     const uint8_t *pass, int pass_len,
                     sbx_tq8_cert_info *out,
                     sbx_tq8_go go, void *ctx);

/* Copy the public X.509 certificate DER out of a .p12 opened with `pass`
 * into `out`; returns the DER length or a negative error. The certificate
 * is public (not secret), so it may be kept unsealed on the card; the
 * sender needs it for the .tq8 tCERT record (B4.2). */
int sbx_tq8_p12_cert_der(const uint8_t *p12, int p12_len,
                         const uint8_t *pass, int pass_len,
                         uint8_t *out, int out_cap,
                         sbx_tq8_go go, void *ctx);

/* Fill `out` from a certificate alone (DER, as sbx_tq8_p12_cert_der gave it),
 * the same way: 0, or a negative error code. No heap. */
int sbx_tq8_cert_info_der(const uint8_t *der, int der_len, sbx_tq8_cert_info *out);

/* The certificate (DER) that a signed .tq8 of sbx_tq8_build_lotw has in it,
 * into `out`: its length, or a negative error code (also for a file with two,
 * or one that is not as that function wrote it). `text` is room for the file
 * without its wrapper (file_len is enough), apart from the others. No heap. */
int sbx_tq8_file_cert(const uint8_t *file, int file_len, uint8_t *text, int text_cap, uint8_t *out, int out_cap);

/* Zeros over the working memory (25 kB of heap) of a call above whose task
 * was suspended for good in the middle: a decrypted key may be in it. It
 * stays allocated; no lock of the heap is taken. Its size, or 0: none was. */
int sbx_tq8_scratch_wipe(void);

/* The sealed-file size for a plain_len-byte key. */
size_t sbx_tq8_sealed_len(size_t plain_len);

/* Seal `plain` under `pass` into `out`; returns the sealed length or a
 * negative error code. `salt` and `iv` are 16 fresh random bytes. */
int sbx_tq8_seal(const uint8_t *plain, int plain_len,
                 const uint8_t *pass, int pass_len,
                 uint32_t rounds,
                 const uint8_t *salt, const uint8_t *iv,
                 uint8_t *out, int out_cap);

/* The same, ended by @go (SBX_TQ8_STOPPED, and @out as it was). */
int sbx_tq8_seal_while(const uint8_t *plain, int plain_len,
                       const uint8_t *pass, int pass_len,
                       uint32_t rounds,
                       const uint8_t *salt, const uint8_t *iv,
                       uint8_t *out, int out_cap,
                       sbx_tq8_go go, void *ctx);

/* Open a .p12 with its TQSL password `file_pass` and seal the private key
 * under the radio-typed `seal_pass` into `out`, in one call so the plaintext
 * key never crosses to C (B5.4 step 6, B5.7). Returns the sealed length or a
 * negative error code. `salt` and `iv` are 16 fresh random bytes. The signer
 * (cloud/b4-log-upload) opens the result with sbx_tq8_open_seal and reads the
 * PKCS#8 key DER back out. */
int sbx_tq8_p12_seal(const uint8_t *p12, int p12_len,
                     const uint8_t *file_pass, int file_pass_len,
                     const uint8_t *seal_pass, int seal_pass_len,
                     uint32_t rounds,
                     const uint8_t *salt, const uint8_t *iv,
                     uint8_t *out, int out_cap,
                     sbx_tq8_go go, void *ctx);

/* Open a sealed file under `pass` into `out`; returns the key length or a
 * negative error code (a wrong passphrase or damage is one code). */
int sbx_tq8_open_seal(const uint8_t *sealed, int sealed_len,
                      const uint8_t *pass, int pass_len,
                      uint8_t *out, int out_cap,
                      sbx_tq8_go go, void *ctx);

/* --- Sending the signed log (cloud/b4-log-upload) ---------------------- */

/* One string field of an sbx_tq8_item: `ptr`/`len` ASCII bytes, or a null
 * `ptr` / zero `len` for an empty field. */
typedef struct {
    const uint8_t *ptr;
    int32_t        len;
} sbx_str;

/* One contact to sign and the station location it was made from, in the
 * signature field order (docs/LOGGING_DESIGN.md B4.2). Empty fields are
 * left out of the record and the signed string. */
typedef struct {
    /* location */
    sbx_str au_state, ca_province, ca_us_park, cn_province, cqz, dx_us_park,
            fi_kunta, gridsquare, iota, ituz, ja_city_gun_ku, ja_prefecture,
            ru_oblast, us_county, us_park, us_state;
    /* contact */
    sbx_str call, band, band_rx, freq, freq_rx, mode, prop_mode,
            qso_date, qso_time, sat_name;
} sbx_tq8_item;

/* Build one gzip .tq8 for a batch of @n_items contacts that share one
 * certificate, into @out (at most @out_cap). @key_der is the PKCS#8 key
 * from sbx_tq8_open_seal; @cert_der the public certificate. @outcomes (at
 * least @n_items long) gets 0 for a signed contact or a negative tq8 error
 * code for one the service's own refusals hold (it writes nothing). @go,
 * if not 0, is called before each contact with @ctx and the number done: 0
 * stops the file (SBX_TQ8_STOPPED). No heap.
 * Returns the number signed (>= 0) with the .tq8 length in *@out_len, or a
 * negative code for a fatal problem (a key or cert that will not parse,
 * SBX_TQ8_NOT_KEYS: @cert_der is not that key's; a
 * non-ASCII field, or @out too small). */
int sbx_tq8_build_lotw(const uint8_t *key_der, int key_der_len,
                       const uint8_t *cert_der, int cert_der_len,
                       const uint8_t *ident, int ident_len,
                       const sbx_tq8_item *items, int n_items,
                       int32_t *outcomes,
                       uint8_t *out, int out_cap, int *out_len,
                       sbx_tq8_go go, void *ctx);

/* Build the multipart/form-data body (one `upfile` part,
 * application/octet-stream, named @filename) around @content into @out.
 * Returns the body length or a negative code. */
int sbx_tq8_multipart(const uint8_t *boundary, int boundary_len,
                      const uint8_t *filename, int filename_len,
                      const uint8_t *content, int content_len,
                      uint8_t *out, int out_cap);

/* The Content-Type header value for that boundary, into @out. Length or a
 * negative code. */
int sbx_tq8_content_type(const uint8_t *boundary, int boundary_len,
                         uint8_t *out, int out_cap);

/* Reply codes from sbx_tq8_upload_reply. */
#define SBX_TQ8_UPL_NONE     0
#define SBX_TQ8_UPL_ACCEPTED 1
#define SBX_TQ8_UPL_REJECTED 2

/* Read the LoTW HTML reply: SBX_TQ8_UPL_*, with the .UPLMESSAGE. text (if
 * any) copied NUL-ended into @msg (truncated to @msg_cap) and its byte
 * length in *@msg_len. -1 for bad args. */
int sbx_tq8_upload_reply(const uint8_t *html, int html_len,
                         uint8_t *msg, int msg_cap, int *msg_len);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_TQ8_H */
