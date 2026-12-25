/* MESSAGES.BIN's pure parts (apps/messages, docs/MANUAL.md): no screen,
 * radio or FFI call, so they are tested on a PC (tests/test_messages.c).
 *
 * The message texts themselves (the ICS-213 General Message and the ARRL
 * radiogram: fields, build, parse, view, check) are the library's
 * (shackbox_traffic.h); these are only the app's own helpers around them:
 *   - which kind a saved file is, and a one-line label for the list;
 *   - the draft file a half-finished form is kept in, so it survives a
 *     power cut (build and read as FIELD=value lines, each field one line,
 *     newlines and backslashes escaped);
 *   - the saved files' names, MSGnnnnn.TXT.
 * Nothing here transmits or can enable transmit. */
#ifndef MSG_FORM_H
#define MSG_FORM_H

#include <stdint.h>

enum msg_kind { MSG_KIND_NONE, MSG_KIND_ICS, MSG_KIND_RG };

/* the most characters a saved message or a draft takes (both kinds fit:
 * the library keeps about 2.6 kB of ICS-213 and 1.3 kB of radiogram, and
 * the draft's escaping and FIELD= tags at most double a value) */
#define MSG_DOC_MAX 6144

/* a draft value at most this, decoded (a field is skipped if its decoded
 * value would be longer: the library's longest field is the 1000-char
 * message or reply) */
#define MSG_VAL_MAX 1024

/* the kind of a saved message from its first bytes: ICS if it starts with
 * the ICS-213 layout's first line, else RG if the start is printable text
 * (this app writes only those two into its folder), else NONE */
enum msg_kind msg_kind_of(const char *data, int len);

/* a one-line label for the list (@out, @cap, NUL-terminated): the kind and
 * a hint read from @data's first bytes (RG: its first line; ICS: its
 * SUBJECT or TO NAME line). Printable ASCII only; never a crash on junk. */
void msg_label(enum msg_kind kind, const char *data, int len, char *out, int cap);

/* "MSGnnnnn.TXT" for number @n (0..99999) into @out (at least 13 bytes) */
void msg_name(unsigned n, char *out);
/* the number in a name "MSGnnnnn.TXT" (exactly 5 digits), or -1 if it is
 * not one of this app's saved-message names */
int msg_num_of(const char *name);

/* ----- the draft file ----- */

/* one field as the caller reads it (the FFI's sbx_*_get), for msg_draft_build */
struct msg_pair {
    uint8_t field;       /* the library's field number (SBX_ICS_* or SBX_RG_*) */
    const char *val;     /* its value, NUL-terminated (may hold '\n') */
};

/* Write a draft of @kind holding @n fields into @out (@cap): a magic line,
 * a kind line, then one FIELD=value line per non-empty value, with '\n' as
 * "\n" and '\\' as "\\". Returns the length (NUL-terminated), or -1 if it
 * does not fit or @kind is NONE. */
int msg_draft_build(enum msg_kind kind, const struct msg_pair *p, int n, char *out, int cap);

/* Read a draft: *@kind is set, then @set is called for each FIELD=value
 * line with the field number and the decoded, NUL-terminated value (at
 * most MSG_VAL_MAX; a longer or malformed line is skipped). Returns 0 if
 * the magic and a kind line were found, -1 otherwise (then *@kind is NONE
 * and @set was not called). @data need not be NUL-terminated. */
int msg_draft_read(const char *data, int len, enum msg_kind *kind,
                   void (*set)(void *ctx, uint8_t field, const char *val), void *ctx);

#endif
