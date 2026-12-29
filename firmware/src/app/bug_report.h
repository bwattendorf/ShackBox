/* The one-file bug report (docs/BUG_REPORT.md), built on the radio
 * (bug_report.c): shackbox-modes' bugreport writes the file a line at a
 * time and redacts as it goes (each secret value given becomes "***", a
 * secret-keyed line is dropped); this file adds the radio's own nets for
 * the log's lines before they reach it:
 *
 *   - a line with a private word in it is left out whole: a position or
 *     grid (lat, lon, grid, locator, position, gps, nmea, fix), a serial,
 *     an address (mac, bssid, ssid, bt, bdaddr, addr, ip), the EEPROM, a
 *     password, PIN, key, token or secret;
 *   - in the rest, an IPv4 address, a MAC or Bluetooth address (six hex
 *     pairs with ':' or '-') and a 6- or 8-character Maidenhead grid are
 *     each written "***".
 *
 * The report never has a file's contents in it: not WIFI.TXT, HOTSPOT.TXT,
 * WINLINK.TXT, the EEPROM backups or any Icom file; only the version, the
 * page open, a few plain settings and the log's last lines (whose
 * passwords log.c already wrote as stars). Pure: no card, no heap. */
#ifndef BUG_REPORT_H
#define BUG_REPORT_H

#include <stdint.h>

#define BUG_SECRETS 4
#define BUG_SETTINGS 16
#define BUG_LINE_MAX 448                /* a log line at most (log.h LOG_LINE_MAX) */

struct bug_report_in {
    const char *version;                /* the program's name and version */
    const char *page;                   /* the page open ("" none) */
    const char *set_key[BUG_SETTINGS], *set_val[BUG_SETTINGS];  /* plain settings, n_set of them */
    int n_set;
    const char *secret[BUG_SECRETS];    /* values never to appear (the grid ...), n_secret of them */
    int n_secret;
    /* the log's next line into @out (@max), NUL-ended: its length, 0 at the end */
    int (*next_line)(void *ctx, char *out, int max);
    void *ctx;
};

/* 1 if log line @line may go in (no private word), 0 if it is left out */
int bug_line_keep(const char *line);
/* @in with every IPv4 address, MAC/Bluetooth address and long grid as
 * "***", into @out (@size, NUL-ended, cut to fit) */
void bug_line_scrub(const char *in, char *out, int size);

/* The report into @buf (@cap bytes): its length, or -1 if it did not fit
 * (lines left out, and the count of them, at the end of [LOG]) */
int bug_report_build(const struct bug_report_in *in, uint8_t *buf, int cap);

#endif
