/* WINLINK.TXT in \SHACKBOX\CONFIG (sd_paths.h SDF_WINLINK): the gateway
 * list's settings, read and written as wifi.c does WIFI.TXT (wl_cfg.c:
 * the text only, no card here, for the host tests).
 *
 *   KEY=            the operator's OWN Winlink API access key (each ham
 *                   asks a Winlink administrator for one; ShackBox ships
 *                   none and never uses another program's). A secret:
 *                   masked on the screen, never in the log (log_secret),
 *                   sent only to api.winlink.org.
 *   AUTO_REFRESH=OFF   ON: the list fetched again when older than
 *                   REFRESH_HOURS, over Wi-Fi only, with a key, while
 *                   MENU > DIGITAL > WL GATEWAYS is open
 *   REFRESH_HOURS=24   12..720 (Winlink asks for requests only as needed)
 *
 * The Winlink account password is NOT in this file: it is typed on the
 * radio and kept in RAM only (wl_run.h). */
#ifndef WL_CFG_H
#define WL_CFG_H

#define WL_KEY_MAX        64
#define WL_HOURS_DEFAULT  24
#define WL_HOURS_MIN      12
#define WL_HOURS_MAX      720
#define WL_CFG_TEXT_MAX   768

struct wl_cfg {
    char key[WL_KEY_MAX + 1];           /* "" none */
    int auto_refresh;                   /* 0 OFF (the default), 1 ON */
    int hours;                          /* WL_HOURS_MIN..WL_HOURS_MAX */
};

void wl_cfg_default(struct wl_cfg *c);
/* the file's text (@n bytes, need not end in NUL) into *@c: what it has
 * replaces the default; lines it does not know, and bad values, are
 * skipped. The count of lines used. */
int wl_cfg_parse(const char *text, int n, struct wl_cfg *c);
/* the file's text into @out (@cap): its length, or -1 too small */
int wl_cfg_format(const struct wl_cfg *c, char *out, int cap);
/* a key typed: 1..WL_KEY_MAX printable characters, no spaces: 0 or -1 */
int wl_key_ok(const char *k);

#endif
