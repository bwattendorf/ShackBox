/* MENU > DIGITAL > HOME's codes (home_cfg.c): \SHACKBOX\CONFIG\HOME.CSV, read by
 * the card's owner (home.c), parsed here. Pure C. The file:
 *
 *   # HOME.CSV: DTMF codes for home automation (docs/HOME_AUTOMATION.md)
 *   #pin,4711
 *   #lockout,3,15
 *   #freq,145.525
 *   #mqtt,192.168.1.10,1883,USER,PASSWORD
 *   #client,open705
 *   code,name,type,target,payload
 *   11,Porch on,GET,http://192.168.1.20/relay/0?turn=on,
 *   12,Porch off,GET,http://192.168.1.20/relay/0?turn=off,
 *   21,Lamp,POST,http://192.168.1.10:8123/api/webhook/WEBHOOK_ID,{"on":1}
 *   31,Fan on,MQTT,home/fan/set,ON
 *
 * Settings, each a line of its own starting with '#' and a keyword right
 * after it; any other line starting with '#' is a comment, as are blank
 * lines and the header line (first field "code"):
 *
 *   #pin,DIGITS          the PIN, HOME_PIN_MIN..HOME_PIN_MAX of 0-9 A-D;
 *                        required: without one no code is acted on
 *   #lockout,N,MINUTES   N wrong PINs in a row lock it for MINUTES (3, 15)
 *   #freq,MHZ            only heard on this frequency (to 1 kHz); none: any
 *   #mqtt,HOST,PORT,USER,PASSWORD   the broker (PORT 1883 if empty; USER
 *                        and PASSWORD may be left out)
 *   #client,ID           the MQTT client id (HOME_CLIENT_DEFAULT if none)
 *
 * A code line: CODE (1..HOME_CODE_MAX of 0-9 A-D: what is keyed after the
 * PIN), NAME (shown; up to HOME_NAME_MAX characters), TYPE (GET, POST or
 * MQTT, any case), TARGET (GET, POST: the URL, http:// only, LAN; MQTT:
 * the topic, no + or #), PAYLOAD (POST: the body, sent as JSON when it
 * starts with { or [, else as text/plain; MQTT: the message; GET: left
 * empty). PAYLOAD is the rest of the line, commas and all; the other
 * fields have none. Spaces around a field are dropped. A line that is not
 * right is skipped and counted; a code given twice keeps the first.
 *
 * Secrets (the PIN, the broker's password, a webhook's id in a URL) are
 * never logged or shown: home_mask_url() for a URL. */
#ifndef HOME_CFG_H
#define HOME_CFG_H

#include <stdint.h>
#include "sd_paths.h"

#define HOME_FILE_MAX   6144            /* bytes: a bigger file is refused */
#define HOME_N          16              /* codes */
#define HOME_CODE_MAX   8
#define HOME_PIN_MIN    4
#define HOME_PIN_MAX    8
#define HOME_NAME_MAX   15
#define HOME_TARGET_MAX 120             /* a URL or a topic */
#define HOME_PAYLOAD_MAX 120
#define HOME_HOST_MAX   63
#define HOME_USER_MAX   32
#define HOME_PASS_MAX   48
#define HOME_CLIENT_MAX 23              /* MQTT 3.1.1: what every broker must take */
#define HOME_CLIENT_DEFAULT "open705-home"
#define HOME_LOCK_N     3
#define HOME_LOCK_MIN   15

enum { HOME_GET, HOME_POST, HOME_MQTT };

struct home_entry {
    char code[HOME_CODE_MAX + 1];
    char name[HOME_NAME_MAX + 1];
    uint8_t type;                       /* HOME_GET .. HOME_MQTT */
    char target[HOME_TARGET_MAX + 1];
    char payload[HOME_PAYLOAD_MAX + 1];
};

struct home_cfg {
    int n;
    struct home_entry e[HOME_N];
    char pin[HOME_PIN_MAX + 1];         /* "" none */
    int lock_n, lock_min;
    uint32_t freq_hz;                   /* 0: any */
    char mqtt_host[HOME_HOST_MAX + 1];  /* "" no broker */
    uint16_t mqtt_port;
    char mqtt_user[HOME_USER_MAX + 1], mqtt_pass[HOME_PASS_MAX + 1];
    char client[HOME_CLIENT_MAX + 1];
};

/* @text (NUL-terminated) into @c: the codes found. *@bad (if not 0)
 * counts the lines skipped, *@first_bad (if not 0) the first one's number
 * (1 the first line; 0 none). */
int home_cfg_parse(const char *text, struct home_cfg *c, int *bad, int *first_bad);
/* the entry for @code, or -1 */
int home_cfg_find(const struct home_cfg *c, const char *code);
const char *home_type_name(int type);   /* "GET", "POST", "MQTT" */

struct home_url {
    char host[HOME_HOST_MAX + 1];
    uint32_t ip;                        /* host order, if @host is an IPv4 address; else 0 */
    uint16_t port;
    const char *path;                   /* in the URL given: from its '/' ("/" if none) */
};
/* http://HOST[:PORT][/PATH]: 0, -1 not such a URL, -2 https (not done) */
int home_url_parse(const char *url, struct home_url *u);
/* a dotted IPv4 address: host order, or 0 */
uint32_t home_ip_parse(const char *s);
/* @url for a log or the screen: "http://HOST:PORT/..." (the path, which may
 * hold a webhook's id or a key, left out) */
void home_mask_url(const char *url, char *out, int size);

#endif
