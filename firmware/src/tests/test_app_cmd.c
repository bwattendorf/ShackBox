/* The console's "app NAME [FREQ [MODE]] [k=v ...]" (app/app_cmd.c): its
 * words into a file name and a launch block, or refused with why; nothing
 * started here. */
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "gps.h"
#include "../app/app_cmd.c"

struct gps_state gps;
struct radio_state radio;
int apps_state(void) { return APPS_IDLE; }
int apps_list(struct apps_entry *out, int max) { return 0; }
void apps_scan(void) { }
static int started, may = 1;
int apps_asks(const char *file)          /* nobody controls it over the network here */
{
    (void)file;
    return 0;
}

int apps_start_with(const char *file, uint32_t hz, int mode, int page, uint32_t utc, const struct launch_in *in)
{
    started++;
    return 0;
}
int remote_may_leave(const char *what) { return may; }
const char *menu_ui_page(void) { return "none"; }
enum page menu_nav_find(const char *name, int *digi) { return P_NONE; }
uint32_t utc_clock_unix(void) { return 0; }
const char *check_head(const uint8_t *file, uint32_t size, uint32_t limit) { return "not here"; }
const char *preset_mode_name(int m)
{
    static const char *const n[] = { "LSB", "USB", "CW", "CW-R", "RTTY", "AM", "FM", "WFM", "DV", "DMR", "YSF", "P25",
                                     "M17", "NXDN48", "NXDN96" };

    return m >= 0 && m < 15 ? n[m] : "?";
}
int same_text(const char *a, const char *b)
{
    for (; *a && *b; a++, b++)
        if ((*a | 0x20) != (*b | 0x20))
            return 0;
    return *a == *b;
}
int radio_can_tune(uint32_t hz) { return hz >= 30000 && hz <= 470000000; }
int radio_mode_ok(int m, uint32_t hz) { return radio_can_tune(hz) && (m != RADIO_WFM || hz > 76000000); }

static char file[APP_FILE_MAX + 1];
static struct launch_in in;

static const char *parse(const char *a, const char *b, const char *c, const char *d)
{
    char *v[] = { (char *)a, (char *)b, (char *)c, (char *)d };
    int n = 0;

    while (n < 4 && v[n])
        n++;
    return app_cmd_parse(n, v, radio_can_tune, radio_mode_ok, file, &in);
}

int main(void)
{
    char *jt9[] = { "JT9" };

    CHECK(parse("jt9", 0, 0, 0) == 0);
    CHECK_STR(file, "JT9.BIN");
    CHECK_EQ(in.source, LAUNCH_SRC_CONSOLE);
    CHECK_EQ(in.has_tune, 0);
    CHECK(parse("JT9", "14.078", "usb", "call=W1AW") == 0);
    CHECK_EQ(in.has_tune, 1);
    CHECK_EQ(in.tune.rx, 0);
    CHECK_EQ(in.tune.hz, 14078000);
    CHECK_EQ(in.tune.mode, RADIO_USB + 1);
    CHECK_STR(launch_in_arg(&in, "call"), "W1AW");
    CHECK(parse("NAVTEX", "518000", "view=MSGS", 0) == 0);     /* the mode left as it is */
    CHECK_EQ(in.tune.hz, 518000);
    CHECK_EQ(in.tune.mode, 0);
    CHECK_STR(launch_in_arg(&in, "view"), "MSGS");
    CHECK(parse("SAT", "sat=ISS", 0, 0) == 0);
    CHECK_EQ(in.has_tune, 0);

    CHECK(parse("BOOT", 0, 0, 0) != 0);                         /* not apps */
    CHECK(parse("APP", 0, 0, 0) != 0);
    CHECK(parse("..\\X", 0, 0, 0) != 0);
    CHECK(parse("AVERYLONGNAME", 0, 0, 0) != 0);
    CHECK(parse("", 0, 0, 0) != 0);
    CHECK(parse("JT9", "20M", 0, 0) != 0);
    CHECK(parse("JT9", "900.0", 0, 0) != 0);
    CHECK(parse("JT9", "14.078", "WFM", 0) != 0);
    CHECK(parse("JT9", "14.078", "ZZ", 0) != 0);
    CHECK(parse("JT9", "14.078", "FreeDV", 0) != 0);            /* no such mode here */
    CHECK(parse("JT9", "=x", 0, 0) != 0);
    CHECK(parse("JT9", "a=b", "14.078", 0) != 0);               /* the frequency first */

    /* refused while transmitting; started otherwise */
    may = 0;
    cmd_app(1, jt9);
    CHECK_EQ(started, 0);
    may = 1;
    cmd_app(1, jt9);
    CHECK_EQ(started, 1);
    return check_done("app_cmd");
}
