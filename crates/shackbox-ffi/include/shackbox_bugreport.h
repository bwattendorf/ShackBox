/* One-file bug report for ShackBox (shackbox-modes, crates/bugreport and
 * crates/shackbox-ffi/src/bugreport_if.rs): build one small text file for
 * the SD card, a line at a time, into a caller-owned buffer, redacting every
 * secret as it is written so the file that lands on the card is already safe
 * to attach to a public issue.
 *
 * The caller fills a struct sbx_bug_secrets with the radio's own secret
 * values (the Wi-Fi name and password, the console password, the Winlink
 * key, the serial number, the EEPROM tag) and its Maidenhead grid. Then each
 * secret value is replaced by "***" wherever it appears, a secret-keyed line
 * is dropped whole, and the grid is cut to its first four characters. See
 * docs/BUG_REPORT.md for the file format and docs/BUG_BUNDLE.md for the PC
 * scrubber of the older folder bundle.
 *
 * Nothing here keys the radio or changes a setting; it only reads what the
 * caller passes and writes the file. Integers and pointers only. */
#ifndef SHACKBOX_BUGREPORT_H
#define SHACKBOX_BUGREPORT_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SBX_BUG_MAX_SECRETS 16

/* The radio's secret values, borrowed for the whole build. A null pointer
 * or a length <= 0 is an empty (ignored) entry. */
struct sbx_bug_secrets {
    const uint8_t *values[SBX_BUG_MAX_SECRETS];
    int32_t value_len[SBX_BUG_MAX_SECRETS];
    int32_t n_values;
    const uint8_t *grid;   /* NULL for none; cut to 4 chars wherever seen */
    int32_t grid_len;
};

/* The output buffer and the running offset. ok is 1 while the build is fine
 * and 0 once the buffer overflowed. Do not write these fields yourself after
 * sbx_bug_begin; the calls below maintain them. */
struct sbx_bug {
    uint8_t *buf;
    int32_t cap;
    int32_t n;
    int32_t ok;
    const struct sbx_bug_secrets *sec;   /* may be NULL */
};

/* Start a bundle in buf (capacity cap), writing the magic first line
 * "SHACKBOX-BUGREPORT 1\n". sec may be NULL (the by-key net still applies).
 * sec's pointers must stay valid until the build is finished. */
void sbx_bug_begin(struct sbx_bug *b, uint8_t *buf, int cap,
                   const struct sbx_bug_secrets *sec);

/* Append a "[name]\n" section header. Use "VERSION", "WHERE", "SETTINGS",
 * "STARTLOG", "LOG", "SCREENSHOT". */
void sbx_bug_section(struct sbx_bug *b, const uint8_t *name, int len);

/* Append a redacted version/info line (with its newline). A secret-keyed
 * line (e.g. "serial: ...") is dropped; a grid-keyed line is trimmed. */
void sbx_bug_info(struct sbx_bug *b, const uint8_t *line, int len);

/* Append a redacted "key: value" setting line (with its newline). The key
 * decides: a secret key drops the line, a grid key trims the value to four
 * characters; every value is then value-scrubbed. */
void sbx_bug_setting(struct sbx_bug *b, const uint8_t *key, int klen,
                     const uint8_t *value, int vlen);

/* Append a redacted free-text log line (with its newline): scrubbed by
 * value, and dropped if it parses as a secret-keyed "key: value". */
void sbx_bug_log(struct sbx_bug *b, const uint8_t *line, int len);

/* The bundle's length in bytes, or -1 if the buffer overflowed (then the
 * contents are not usable: build again into a bigger buffer). */
int sbx_bug_finish(const struct sbx_bug *b);

#ifdef __cplusplus
}
#endif

#endif /* SHACKBOX_BUGREPORT_H */
