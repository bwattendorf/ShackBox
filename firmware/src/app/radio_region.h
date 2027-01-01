/* Is this IC-705 an export (E) or a Japanese (J) radio? (radio_region.c)
 *
 * Read at start, never written: nothing here writes the EEPROM or the
 * flash. Two records, from the observed behaviour of the stock radio:
 *   - the sub-CPU's program version, in the block it reports at start
 *     (drivers/sublink.c): "120E00101E00" on an E radio, its region letter
 *     at 0x06 and again at 0x0C; a J radio's is expected to say 'J' there
 *     (inferred, not yet seen on a J radio). The primary record.
 *   - the tag the stock firmware keeps in the EEPROM at 0x3FCC0..0x3FCCF,
 *     "SX4075 V4.51-E00" ("-J00" on a J radio), its letter at 0x3FCCD. The
 *     second record. A stock reset can leave "Partial" or "VFO Rst" there
 *     until the next stock start: then it has no letter.
 *   - the radio's destination code, the sub-CPU's
 *     0x00..0x02 and the stock firmware's copy at EEPROM 0x3FC81..0x3FC84.
 * The radio's serial number (EEPROM 0x3FF50..) is never read.
 *
 * What is done (radio_region_decide):
 *   sub-CPU \ tag    E           J              none
 *   E                E           held, JP       E
 *   J                held, JP    JP             JP
 *   other letter     held        JP             held
 *   no report        held        held, JP       held
 * JP: tx_guard_set_radio_jp(), Japan's band plan until power-off. Held:
 * tx_guard_hold(TXG_HOLD_STUCK), every keying refused until power-off.
 * Any J seen locks Japan's plan as well (it only ever narrows). E: the
 * transmit plan its destination code gives (radio_region_plan, below).
 * From radio_region_begin until then transmit is held, and the plan is
 * the narrowest. */
#ifndef RADIO_REGION_H
#define RADIO_REGION_H

#include <stdint.h>

#define RADIO_REGION_JP   1             /* Japan's plan, locked */
#define RADIO_REGION_HOLD 2             /* every keying refused until power-off */

/* the sub-CPU's report: no whole block in this long after the start, and
 * the region is taken as not known */
#define RADIO_REGION_WAIT_MS 15000

/* EEPROM addresses (the stock firmware's linear ones, drivers/eeprom.h) */
#define RADIO_REGION_EE_TAG  0x3FCC0    /* 16 bytes */
#define RADIO_REGION_EE_CODE 0x3FC81    /* 4 bytes */

/* the sub-CPU's region letter from its block @regs: 'E' or 'J'; '?' for
 * anything else (no version there, or its two letters disagree) */
int radio_region_sub_letter(const uint8_t *regs);
/* the EEPROM tag's letter: 'E' or 'J' for "SX4075 Vd.dd-E.."/"-J..";
 * 0 for anything else ("Partial", "VFO Rst", blank, garbage) */
int radio_region_tag_letter(const uint8_t *tag);
/* @sub: radio_region_sub_letter's, or 0 for no report; @tag: as
 * radio_region_tag_letter's (0 also for an EEPROM not read). RADIO_REGION_*
 * bits: 0 for an E radio. */
int radio_region_decide(int sub, int tag);

/* -- an E radio's transmit plan, from its destination code (the HIGH fix
 * of 2026-12-20: before it every E radio got the US plan, so a European or
 * UK IC-705 could transmit where its own stock firmware would not). Two
 * records of the code, both only read:
 *   - the sub-CPU's block bytes 0x00..0x02: the diode matrix D921..D940
 *     on the main unit (docs/ic705/SUBCPU.md 7.1), which Icom's radios use
 *     to set their version (destination); the stock radio's records 19..24
 *     (30..74.8 MHz) depend on it (docs/ic705/DSP.md);
 *   - the stock firmware's copy at EEPROM 0x3FC81..0x3FC84.
 * A plan is given only when BOTH records are read and BOTH match one
 * entry below; anything else (a code not in the table, one record not
 * read, the two disagreeing) gets the narrowest plan (TXG_REGION_NARROW),
 * which the operator may widen from the USB console ("tx region"). A J
 * radio is Japan's, as above, whatever its code.
 * The table holds the one radio read so far: the US IC-705 ShackBox is
 * developed on (stock plan US), read with the console's "region" on
 * 2026-12-20: sub-CPU f1 4f 70, EEPROM f1 4f 70 00, tag "-E00" (its EEPROM
 * backup of 2026-12-16 has the same at 0x3FC81). docs/ic705/SUBCPU.md 7.1
 * gives 71 4d 70 for the matrix: the live read differs in bits 7 and 1,
 * so that note is not the plan code; the live read is used. The second
 * entry is a radio sold in Spain, its owner's report in issue #215
 * (2026-12): sub-CPU e9 2f 71, EEPROM e9 2f 71 00, stock plan "Europe
 * (CEPT)". So a European radio does read differently. TODO: Canada's and
 * the UK's, and whether every European radio has Spain's code: any other
 * code gets the narrowest plan until its owner chooses. */
struct radio_region_code {
    uint8_t sub[3];                     /* the sub-CPU's 0x00..0x02 */
    uint8_t ee[4];                      /* EEPROM 0x3FC81..0x3FC84 */
    int plan;                           /* TXG_REGION_* */
    const char *what;                   /* for the log */
};
extern const struct radio_region_code radio_region_codes[];
extern const int radio_region_n_codes;
/* the plan for @sub (0: no report) and @ee (0: not read): TXG_REGION_* of
 * the matching entry, else TXG_REGION_NARROW */
int radio_region_plan(const uint8_t *sub, const uint8_t *ee);

/* what was read and decided, for the console and the screen */
struct radio_region {
    int state;                          /* 0 waiting, 1 decided, 2 decided, no report in time */
    int sub;                            /* the sub-CPU's letter ('E' 'J' '?'), 0 no report */
    char sub_ver[13];                   /* its version, 0x03..0x0E, '.' for unprintable */
    uint8_t sub_code[3];                /* its 0x00..0x02 */
    int ee_tag;                         /* 0 the EEPROM tag read, -1 not */
    char tag[17];                       /* the EEPROM tag, '.' for unprintable */
    int tag_letter;                     /* radio_region_tag_letter's */
    int ee_code_ok;                     /* 1 the code below read */
    uint8_t ee_code[4];                 /* EEPROM 0x3FC81..0x3FC84 */
    int verdict;                        /* RADIO_REGION_* */
    int plan;                           /* the transmit plan given (TXG_REGION_*) */
};
const struct radio_region *radio_region_get(void);
/* 1 if the transmit plan in force is Japan's (tx_guard_region), read
 * only: for a page that marks channels against the bands (chirp_file.c)
 * without naming tx_guard */
int radio_region_jp(void);
/* 1 if it is the US one: for the receive side's regional defaults (WFM's
 * de-emphasis, app/voice_radio.c), read only */
int radio_region_us(void);

/* whose band plans the receive lists take (app/scanner_sets.h), from the
 * plan in force, read only: the US and Canada, the UK and Europe, Japan; 0
 * when the radio's own code was not recognised */
enum { RADIO_RX_UNKNOWN, RADIO_RX_AMERICAS, RADIO_RX_EUROPE, RADIO_RX_JAPAN };
int radio_region_rx(void);

/* the app at start, before any task can key: transmit held until known */
void radio_region_begin(void);
/* the gui task, every 100 ms: @ms since the start. Reads and decides once
 * the sub-CPU has reported (or RADIO_REGION_WAIT_MS passed); then nothing. */
void radio_region_poll(uint32_t ms);

/* "E (export)", "J (Japan)", "not known: transmit off", "checking" */
void radio_region_line(char *out, int size);
/* the console's "region": its lines, each ending "\n" */
void radio_region_report(char *out, int size);

#endif
