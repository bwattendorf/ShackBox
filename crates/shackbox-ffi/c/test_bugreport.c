/* Host check of the one-file bug-report C interface the way the ShackBox
 * firmware would call it: fill a struct sbx_bug_secrets with FAKE secret
 * values, build a bundle line by line, and prove that no fake secret
 * survives while the useful lines (and the public callsign and the 4-char
 * grid) do, and that an overflow is reported, not written past.
 *   make -C crates/shackbox-ffi/c test
 * Fake data only (a made-up Wi-Fi name and passwords, a made-up serial and
 * EEPROM tag, a made-up grid). W1BAW is the public callsign. */
#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "shackbox_bugreport.h"

#define FAIL(n) do { printf("test_bugreport: fail %d\n", n); return n; } while (0)

static const char *WIFI_SSID   = "HOMENET";
static const char *WIFI_PASS   = "hunter2-wifi";
static const char *CONSOLE_PW  = "letmein-console";
static const char *WINLINK_KEY = "WLKEY-ABCDEF123456";
static const char *SERIAL      = "31002233";
static const char *EEPROM_TAG  = "A261217";
static const char *GRID6       = "FN41bp";

static void add(struct sbx_bug_secrets *s, const char *v)
{
    int i = s->n_values;
    s->values[i] = (const uint8_t *)v;
    s->value_len[i] = (int32_t)strlen(v);
    s->n_values = i + 1;
}

static void section(struct sbx_bug *b, const char *name)
{
    sbx_bug_section(b, (const uint8_t *)name, (int)strlen(name));
}
static void info(struct sbx_bug *b, const char *line)
{
    sbx_bug_info(b, (const uint8_t *)line, (int)strlen(line));
}
static void setting(struct sbx_bug *b, const char *k, const char *v)
{
    sbx_bug_setting(b, (const uint8_t *)k, (int)strlen(k),
                    (const uint8_t *)v, (int)strlen(v));
}
static void logln(struct sbx_bug *b, const char *line)
{
    sbx_bug_log(b, (const uint8_t *)line, (int)strlen(line));
}

int main(void)
{
    struct sbx_bug_secrets sec;
    memset(&sec, 0, sizeof sec);
    add(&sec, WIFI_SSID);
    add(&sec, WIFI_PASS);
    add(&sec, CONSOLE_PW);
    add(&sec, WINLINK_KEY);
    add(&sec, SERIAL);
    add(&sec, EEPROM_TAG);
    sec.grid = (const uint8_t *)GRID6;
    sec.grid_len = (int32_t)strlen(GRID6);

    uint8_t buf[2048];
    struct sbx_bug b;
    sbx_bug_begin(&b, buf, (int)sizeof buf, &sec);

    section(&b, "VERSION");
    info(&b, "ShackBox 0.6.0-beta.1 (APP 2026-12-22)");
    info(&b, "Icom firmware: 1.40");
    info(&b, "SD serial: 31002233");          /* serial-keyed -> dropped */
    section(&b, "WHERE");
    setting(&b, "page", "MENU > DIGITAL > NAVTEX");
    setting(&b, "grid", "FN41bp12");           /* grid key -> FN41 */
    section(&b, "SETTINGS");
    setting(&b, "Transmit", "OFF");
    setting(&b, "Wi-Fi SSID", WIFI_SSID);      /* secret key -> dropped */
    setting(&b, "CONSOLE_PASSWORD", CONSOLE_PW);
    setting(&b, "KEYER macro 1", "CQ CQ DE W1BAW");
    section(&b, "STARTLOG");
    logln(&b, "rails on, flash id 9d 60 15");
    logln(&b, "Wi-Fi joined HOMENET");         /* SSID scrubbed by value */
    section(&b, "LOG");
    logln(&b, "entered letmein-console at the prompt");  /* scrubbed */
    logln(&b, "RSPI transfer timed out");
    section(&b, "SCREENSHOT");
    setting(&b, "file", "\\SHACKBOX\\BUGS\\BUG0001\\SCREEN.BMP");

    int n = sbx_bug_finish(&b);
    if (n <= 0 || n >= (int)sizeof buf) FAIL(1);
    buf[n] = 0;
    const char *s = (const char *)buf;

    /* No fake secret anywhere. */
    if (strstr(s, "HOMENET")) FAIL(2);
    if (strstr(s, "hunter2-wifi")) FAIL(3);
    if (strstr(s, "letmein-console")) FAIL(4);
    if (strstr(s, "WLKEY-ABCDEF123456")) FAIL(5);
    if (strstr(s, "31002233")) FAIL(6);
    if (strstr(s, "A261217")) FAIL(7);
    if (strstr(s, "FN41bp")) FAIL(8);

    /* The useful parts survive. */
    if (strncmp(s, "SHACKBOX-BUGREPORT 1\n", 21) != 0) FAIL(9);
    if (!strstr(s, "ShackBox 0.6.0-beta.1")) FAIL(10);
    if (!strstr(s, "Icom firmware: 1.40")) FAIL(11);
    if (!strstr(s, "page: MENU > DIGITAL > NAVTEX")) FAIL(12);
    if (!strstr(s, "grid: FN41\n")) FAIL(13);
    if (!strstr(s, "Transmit: OFF")) FAIL(14);
    if (!strstr(s, "KEYER macro 1: CQ CQ DE W1BAW")) FAIL(15);
    if (!strstr(s, "W1BAW")) FAIL(16);
    if (!strstr(s, "RSPI transfer timed out")) FAIL(17);
    if (!strstr(s, "[SCREENSHOT]")) FAIL(18);
    if (!strstr(s, "SCREEN.BMP")) FAIL(19);

    /* The dropped lines are gone whole. */
    if (strstr(s, "CONSOLE_PASSWORD")) FAIL(20);
    if (strstr(s, "SD serial")) FAIL(21);
    if (strstr(s, "Wi-Fi SSID")) FAIL(22);

    /* Overflow is reported, not written past the end. */
    uint8_t small[8];
    struct sbx_bug ob;
    sbx_bug_begin(&ob, small, (int)sizeof small, &sec);
    section(&ob, "VERSION");
    info(&ob, "ShackBox 0.6.0");
    if (sbx_bug_finish(&ob) != -1) FAIL(23);

    /* A null builder and a null secrets pointer do not crash. */
    sbx_bug_section(NULL, (const uint8_t *)"X", 1);
    if (sbx_bug_finish(NULL) != -1) FAIL(24);
    uint8_t buf2[128];
    struct sbx_bug nb;
    sbx_bug_begin(&nb, buf2, (int)sizeof buf2, NULL);
    setting(&nb, "grid", "FN41bp");            /* grid key still trims */
    if (sbx_bug_finish(&nb) <= 0) FAIL(25);
    buf2[sbx_bug_finish(&nb)] = 0;
    if (!strstr((const char *)buf2, "grid: FN41\n")) FAIL(26);

    printf("test_bugreport: ok (%d bytes)\n", n);
    return 0;
}
