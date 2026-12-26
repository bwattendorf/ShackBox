/* POTA / SOTA spot lists (pota_spot.c): parsed from the JSON the spot
 * sites give, for MENU > DIGITAL > POTA's Hunter side. No card, no LVGL,
 * no network: the host tests run it (tests/test_pota_spot.c, with bad
 * and fuzzed input).
 *
 * Phase 1 reads the list from a file on the card (pota.h: POTASPOT.JSN,
 * SOTASPOT.JSN). Fetching them over Wi-Fi waits: POTA said its current API
 * is not for third parties (2026-12-24, docs/SERVICES.md), and SOTA has
 * not answered. The formats, from
 * what the sites served on 2026-12-17 (docs/POTA_SOTA.md):
 *   POTA  api.pota.app/spot/activator: an array of objects with
 *         "activator", "reference", "frequency" (kHz, a string: "14062"),
 *         "mode", "spotTime" ("2026-12-17T14:15:00", UTC, no zone),
 *         "locationDesc" ("US-CT"; a park in two states: "US-CT,US-NY")
 *   SOTA  api-db2.sota.org.uk/api/spots/...: an array of objects with
 *         "activatorCallsign", "associationCode" + "summitCode" ("W1",
 *         "AM-001"), "frequency" (MHz, a string: "14.062"), "mode",
 *         "timeStamp" (as POTA's, maybe with fractions of a second)
 * Unknown keys are skipped, nested values too. Anything that is not
 * JSON of that shape stops the parse; the spots before it are kept.
 *
 * Tuning (pota_spot_tune) is only a frequency and a mode for
 * radio_request(); nothing here or in its caller transmits. */
#ifndef POTA_SPOT_H
#define POTA_SPOT_H

#include <stdint.h>
#include "pota.h"

#define POTA_SPOTS_N 24                 /* the newest kept */

struct pota_spot {
    char call[POTA_CALL_MAX + 1];
    char ref[POTA_REF_MAX + 1];
    uint32_t hz;
    char mode[POTA_MODE_MAX + 1];
    int64_t t;                          /* UTC, seconds since 1970; 0 not known */
    uint8_t prog;                       /* POTA_PROG_* */
    char state[3];                      /* POTA: the US state the park is in, "" not known or in more than one */
};

struct pota_spots {
    struct pota_spot s[POTA_SPOTS_N];
    int n;
    int bad;                            /* 1: the text stopped making sense (what was before is kept) */
};

/* @text (@len bytes, not changed, no 0 needed) as spots of @prog into
 * @out, newest first, the newest POTA_SPOTS_N; the number kept. A spot
 * with no call, no reference, or no frequency is left out. */
int pota_spot_parse(int prog, const char *text, int len, struct pota_spots *out);

/* "2026-12-17T14:15:00[.123][Z]" as seconds since 1970, -1 if not */
int64_t pota_spot_time(const char *s, int n);

/* the age of @s at @now (seconds since 1970) as "3m", "1h05", "--" */
void pota_spot_age(char *out, int size, const struct pota_spot *s, int64_t now);

/* What a touch on spot @s tunes to: *@hz, *@mode (RADIO_* or -1: keep
 * the radio's). 0, or -1 if the frequency is not one the receiver covers
 * (0.03 .. 470 MHz): then nothing is tuned. SSB: LSB below 10 MHz, USB
 * above; data modes (FT8, FT4, RTTY, PSK, DATA ...): USB. */
int pota_spot_tune(const struct pota_spot *s, uint32_t *hz, int *mode);
/* pota_tune.c: tune the receiver to @s by radio_request() (receive only);
 * 0, or -1 if pota_spot_tune refused (nothing asked) */
int pota_tune_to(const struct pota_spot *s);

#endif
