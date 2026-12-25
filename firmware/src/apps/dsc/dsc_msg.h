/* DSC's pure parts (dsc_msg.c), no FreeRTOS or LVGL, so the host test
 * (tests/test_dsc_msg.c) can take them apart:
 *
 * - the calls heard: a list of the newest DSC_LIST (the oldest dropped to
 *   make room); a DSC call is a small fixed record (no free text), so
 *   there is no arena;
 * - a call as the page's row and as the reader's lines;
 * - the card's record of a call (appended to DSC.TXT, dsc_rx.c), and when
 *   the file is full and goes to DSC1.TXT (the older part replaced: the
 *   two together stay under 2 x DSC_FILE_MAX);
 * - the named tables (format, category, nature of distress, telecommands,
 *   end-of-sequence) and the MMSI, position and time in words, from the
 *   decoder's struct sbx_dsc_call (shackbox_dsc.h, ITU-R M.493).
 *
 * The DSC frequency presets the page offers are here too. Receive only:
 * nothing here keys or transmits. */
#ifndef DSC_MSG_H
#define DSC_MSG_H

#include <stdint.h>
#include "shackbox_dsc.h"

#define DSC_LIST       48               /* calls kept while the page is open */
#define DSC_FILE_MAX   (128u * 1024u)   /* DSC.TXT at most; then it becomes DSC1.TXT */
#define DSC_RECORD     512              /* one call's card record at most */

struct dsc_entry {
    struct sbx_dsc_call c;              /* the decoded call (shackbox_dsc.h) */
    uint32_t hz;                        /* the frequency it was heard on (the preset's) */
    uint16_t date, time;                /* when heard, FAT format; date 0 unknown */
    uint32_t id;                        /* counts every call added */
};

struct dsc_list {
    struct dsc_entry e[DSC_LIST];       /* oldest first */
    int n;
    uint32_t next_id;
};

void dsc_list_clear(struct dsc_list *l);
/* a call in (its hz/date/time set by the caller; id set here); the oldest
 * dropped until it fits. Returns its index (always n - 1). */
int dsc_list_add(struct dsc_list *l, const struct sbx_dsc_call *c, uint32_t hz, uint16_t date, uint16_t time);
/* the index of the call with this id, -1 if it has been dropped */
int dsc_list_find(const struct dsc_list *l, uint32_t id);

/* the named fields, in words (ITU-R M.493 Tables 3, 9-12); "" if the value
 * is not one of the table's */
const char *dsc_format_name(uint8_t format);
const char *dsc_category_name(uint8_t category);
const char *dsc_nature_name(uint8_t nature);
const char *dsc_telecommand_name(uint8_t t);        /* first telecommand (Table 11) */
const char *dsc_telecommand2_name(uint8_t t);       /* second telecommand (Table 12) */
const char *dsc_eos_name(uint8_t eos);

/* a nine-digit MMSI (digits[9], values 0..9) as "123456789" into @out
 * (@cap bytes, NUL-ended) */
void dsc_mmsi_text(char *out, int cap, const uint8_t digits[9]);
/* the kind of station the MMSI names, in a word: "ship" (first digit
 * 2..7), "coast" (00..), "group" (0 then non-zero); "" otherwise */
const char *dsc_mmsi_kind(const uint8_t digits[9]);

/* the distress position as "43 18.5N 070 12.3W"; "no position sent" or ""
 * (none) by @c->position */
void dsc_pos_text(char *out, int cap, const struct sbx_dsc_call *c);
/* the distress time as "14:32 UTC"; "no time sent" or "" by @c->have_time */
void dsc_time_text(char *out, int cap, const struct sbx_dsc_call *c);
/* the raw message characters (frequency/channel or distress subsequent)
 * as decimal digit pairs, "" if none */
void dsc_message_text(char *out, int cap, const struct sbx_dsc_call *c);

/* the list's row: "HH:MM FORMAT from MMSI EXTRA" ("--:--" with no clock);
 * EXTRA is the nature for a distress, else the category or telecommand */
void dsc_row(char *out, int cap, const struct dsc_entry *e);

/* the reader's lines into @out (@cap bytes, NUL-ended), LF between lines:
 * format/category, from, to, nature, position, time, telecommands,
 * message, EOS, and a repaired/lost note */
void dsc_detail(char *out, int cap, const struct dsc_entry *e);

/* the card's record into @out (@cap bytes): a head line (when, where,
 * format, category), the fields with CR LF line ends, and an empty line.
 * Returns the length. */
int dsc_file_text(char *out, int cap, const struct dsc_entry *e);
/* 1: a file of @size bytes is to become DSC1.TXT before @add more are
 * appended (it would pass DSC_FILE_MAX; an empty one never) */
int dsc_rotate_due(uint32_t size, uint32_t add);

/* The DSC frequency presets the page offers (CHAN): the receiver's channel
 * (SBX_DSC_MF / SBX_DSC_VHF), the mode to tune (KIT_USB / KIT_FM), the
 * dial frequency (Hz) and the assigned frequency shown. */
struct dsc_chan {
    uint8_t channel;                    /* SBX_DSC_MF or SBX_DSC_VHF */
    uint8_t mode;                       /* KIT_USB or KIT_FM (kit_radio.h) */
    uint32_t dial_hz;                   /* where to tune the radio */
    uint32_t shown_hz;                  /* the assigned frequency to show */
};
extern const struct dsc_chan dsc_chans[];
#define DSC_CHANS 7

#endif
