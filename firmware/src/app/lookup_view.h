/* A station's cached online call lookups as lines, two a record
 * (lookup_view.c): the station page's SAVED (stn_ui.c) and the HamClock app.
 *
 * The records come only from the card: \SHACKBOX\CONFIG\LOOKUP.BIN, the
 * cache of shackbox-modes' online lookups (shackbox_lookup.h: fixed
 * SBX_LOOKUP_CACHE_LEN-byte slots, each with its CRC; sbx_lookup_cache_find
 * picks a call's freshest good record from a service). This firmware
 * fetches nothing (no TLS, docs/LOOKUPS.md): no network call, no login, no
 * credential is named here, and nothing is written. No LVGL, so the host
 * test (tests/test_lookup_view.c) runs it. */
#ifndef LOOKUP_VIEW_H
#define LOOKUP_VIEW_H

#include <stdint.h>
#include "shackbox_lookup.h"

/* LOOKUP.BIN's slots read: the file is lent this much (+1 for the NUL
 * cfg_file puts after it) only while it is read; a longer file is not shown */
#define LOOKUP_SLOTS     64
#define LOOKUP_FILE_MAX  (LOOKUP_SLOTS * SBX_LOOKUP_CACHE_LEN)
#define LOOKUP_SERVICES  4              /* SBX_LOOKUP_QRZ .. SBX_LOOKUP_APRSFI */
#define LOOKUP_LINES     (2 * LOOKUP_SERVICES)
#define LOOKUP_LINE_MAX  96
#define LOOKUP_CALL_MAX  12             /* struct sbx_lookup_rec call[13] */

/* @in as the cache keys it: upper case, no spaces, at most
 * LOOKUP_CALL_MAX characters, into @out; 0, or -1 (nothing left: no call) */
int lookup_view_call(const char *in, char out[LOOKUP_CALL_MAX + 1]);

/* @age seconds as "12 min", "5 h", "3 days" into @out */
void lookup_view_age(uint32_t age, char *out, int size);

/* one record's two lines, as lookup_view_lines() makes them */
void lookup_view_rec(const struct sbx_lookup_rec *r, uint32_t now, char name[LOOKUP_LINE_MAX],
                     char place[LOOKUP_LINE_MAX]);

/* @call's records in the cache file @file (@len bytes), QRZ, HamQTH,
 * RadioID then aprs.fi, two lines each into @out (LOOKUP_LINES of them):
 * "QRZ  Name, Town, State, Country" and "FN31pr  DXCC 291  CQ 5  ITU 8
 * 3 days old" ("old" past the service's freshness, the age left out with
 * @now 0: no clock). The records found (lines 2 x that many filled, the
 * rest ""); *@aprsfi 1 if one is aprs.fi's (its credit is shown with it). */
int lookup_view_lines(const uint8_t *file, uint32_t len, const char *call, uint32_t now,
                      char out[LOOKUP_LINES][LOOKUP_LINE_MAX], int *aprsfi);

#endif
