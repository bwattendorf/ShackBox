/* D-STAR's call signs (dv_cs.c): the rules of MENU > DV > CS's fields, with no
 * settings, card or screen here, so the host tests run it
 * (tests/test_dv_cs.c).
 *
 * A D-STAR radio header carries, as the JARL's D-STAR specification and
 * Icom's manuals describe it, four call signs of 8 characters each (padded
 * with spaces) and a 4-character note:
 *   UR   who the call is for: "CQCQCQ", a station's call (callsign
 *        routing), "/" and a repeater (repeater routing: "/N0CALLB"), or a
 *        command to the gateway in position 8: "       U" unlink,
 *        "       E" echo test, "       I" information, a link
 *        ("REF001CL": REF001 module C, L in position 8);
 *   R1   the access repeater: its call, its module letter in position 8
 *        ("N0CALL B"); "DIRECT" for simplex;
 *   R2   its gateway: the same call, G in position 8 ("N0CALL G");
 *        "DIRECT" for simplex;
 *   MY   our own call, and its note (MY2, 4 characters).
 *
 * The fields hold A-Z, 0-9, space and '/'; typed in lower case they are
 * kept in capitals. In the settings (settings.h dv_*) each is kept as the
 * header holds it, space padded, or with byte 0 a NUL when not set. */
#ifndef DV_CS_H
#define DV_CS_H

#define DV_CS_LEN      8                /* UR, R1, R2, MY */
#define DV_CS_NOTE_LEN 4                /* MY's note */

enum { DV_CS_UR, DV_CS_R1, DV_CS_R2, DV_CS_MY, DV_CS_NOTE, DV_CS_N };

/* what UR asks for */
enum { DV_UR_NONE, DV_UR_CQ, DV_UR_CALL, DV_UR_ROUTE, DV_UR_LINK, DV_UR_UNLINK, DV_UR_ECHO,
       DV_UR_INFO };

/* 1 if @c may be in a field (after capitals) */
int dv_cs_char_ok(int c);

/* Field @f as typed (@in) into @out (DV_CS_LEN + 1 bytes; DV_CS_NOTE_LEN
 * + 1 for the note): capitals, padded with spaces to the field's length;
 * "" when it is not set. 0 if taken, else why not (and @out ""):
 *   - at most the field's length, of A-Z 0-9 space '/';
 *   - UR: not empty. One of E, I or U alone goes to position 8 (the
 *     command), another character alone is refused; else as typed,
 *     leading spaces kept (a command typed in full);
 *   - R1, R2: empty or "DIRECT": not set (simplex). Else a repeater: a
 *     call of 3 to 7 letters and digits (a letter and a digit at least),
 *     then its module letter: in position 8 ("N0CALL B" typed with the
 *     spaces), or after one space ("N0CALL B", "W1AW C"), which puts it in
 *     position 8. R1's module is not G (that is a gateway); R2's is G;
 *   - MY: empty (not set), or 3 to 8 letters, digits and '/', a letter
 *     and a digit at least, not starting or ending with '/', no "//", no
 *     space;
 *   - the note: anything of the characters, up to 4. */
const char *dv_cs_take(int f, const char *in, char *out);

/* R1 and R2 together (each as dv_cs_take gives them, "" not set): 0 if
 * they go together, else why not: R2 without R1, or R2 another station's
 * gateway than R1's (the first 7 characters differ) */
const char *dv_cs_pair(const char *r1, const char *r2);

/* @rpt (a repeater, 8 characters) -> its gateway into @gw (9 bytes): the
 * same first 7, G in position 8. 0, or -1 (@gw "") if @rpt is not one. */
int dv_cs_gateway(const char *rpt, char *gw);

/* A heard call's repeaters (the received header's RPT1, RPT2, as the call
 * log keeps them: trailing spaces cut, maybe "") -> R1 and R2 to reach that
 * repeater (DV_CS_LEN + 1 bytes each): the one of them that is a
 * repeater's module (not G, not "DIRECT"), and its gateway. 0, or -1 if
 * neither is (heard simplex), @r1 and @r2 "". */
int dv_cs_from_heard(const char *rpt1, const char *rpt2, char *r1, char *r2);

/* what UR (as dv_cs_take gives it; "" none) asks for */
int dv_cs_ur_kind(const char *ur);
const char *dv_cs_ur_kind_name(int kind);       /* "CQ", "Link", ... */

/* What a D-STAR transmit header would carry from these settings (each
 * field as the settings hold it: up to its length, NUL or space padded,
 * byte 0 NUL not set; @ft8_call SET > My Station's call, up to 11 + NUL):
 * UR "CQCQCQ" when not set; R1 not set: both R1 and R2 "DIRECT"
 * (simplex); R1 set and R2 not (or not R1's gateway): R2 blank, 8 spaces
 * (a call through the repeater alone); MY the saved
 * one or else @ft8_call when it is a MY call (8 or fewer), else "" (none:
 * nothing could be sent). Each out DV_CS_LEN + 1 (@note DV_CS_NOTE_LEN +
 * 1) bytes, space padded; @my "" when there is none. Only the values:
 * nothing here, or in MENU > DV > CS, transmits. */
struct dv_cs_header {
    char ur[DV_CS_LEN + 1], r1[DV_CS_LEN + 1], r2[DV_CS_LEN + 1], my[DV_CS_LEN + 1];
    char note[DV_CS_NOTE_LEN + 1];
};
void dv_cs_header(const char *ur, const char *r1, const char *r2, const char *my,
                  const char *note, const char *ft8_call, struct dv_cs_header *h);

/* a settings field (@n bytes, NUL or space padded) into @out (@n + 1
 * bytes): as kept, ended; "" when not set */
void dv_cs_field(const char *field, int n, char *out);

/* @s (up to @n characters) without its trailing spaces into @out (@n + 1) */
void dv_cs_trim(const char *s, int n, char *out);

#endif
