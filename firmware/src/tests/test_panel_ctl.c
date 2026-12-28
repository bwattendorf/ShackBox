/* The web page's controls (app/panel_ctl.c): every value read as JSON; each
 * control within its range and only where the band and mode have it; on the
 * air only the AF volume; nothing else of the radio's touched. */
#include "host.h"
#include "radio.h"
#include "station_live.h"
#include "../app/panel_ctl.c"

char *strstr(const char *s, const char *want);

struct radio_state radio;
volatile int radio_want_volume = -1, radio_want_bt_volume = -1, radio_want_rf_gain = -1, radio_want_filter = -1,
    radio_want_agc = -1, radio_want_preamp = -1, radio_want_nb = -1, radio_want_nr = -1, radio_want_notch = -1,
    radio_want_rit_on = -1, radio_want_rit = RADIO_RIT_NONE;
static int air, bt, hf = 1, funcs = 1, sql = -1, mode = -1;

int radio_af_is_bt(void) { return bt; }
int station_on_air(void) { return air; }
int radio_filter_count(int m) { return m == RADIO_WFM ? 0 : 3; }
int radio_filter_ok(int m, int f) { (void)m; return f != 1; }
int radio_func_ok(int f, int m) { (void)m; return f == RADIO_FUNC_ATT ? hf : funcs; }
int radio_mode_ok(int m, uint32_t hz) { (void)hz; return m != RADIO_WFM; }
int radio_request_mode(int m, int f) { CHECK_EQ(f, -1); mode = m; return 1; }
void radio_sql(int v) { sql = v; }

int main(void)
{
    static const char *const all[] = { "rf", "sql", "mode", "fil", "agc", "pre", "nb", "nr", "notch", "rit_on", "rit" };
    char j[PANEL_JSON_MAX];

    radio.volume = 120;
    radio.bt_volume = 51;
    radio.rit = -9990;
    radio.mode = RADIO_USB;
    CHECK(panel_json(j, sizeof j) > 0 && strstr(j, "\"af\":120,") && strstr(j, "\"rit\":-9990,"));
    CHECK(j[0] == '{' && j[strlen(j) - 1] == '}');
    bt = 1;
    CHECK(panel_json(j, sizeof j) > 0 && strstr(j, "\"af\":51,"));
    CHECK_EQ(panel_json(j, 40), -1);
    CHECK_EQ(panel_set("af", 9), PANEL_OK);
    CHECK(radio_want_bt_volume == 9 && radio_want_volume == -1);
    bt = 0;

    air = 1;                            /* transmitting: the volume only */
    CHECK_EQ(panel_set("af", 255), PANEL_OK);
    CHECK_EQ(radio_want_volume, 255);
    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++)
        CHECK_EQ(panel_set(all[i], 0), PANEL_ON_AIR);
    CHECK(sql == -1 && mode == -1 && radio_want_rf_gain == -1 && radio_want_filter == -1 && radio_want_nb == -1 &&
          radio_want_rit == RADIO_RIT_NONE && radio_want_rit_on == -1 && radio_want_preamp == -1);
    air = 0;

    for (unsigned i = 0; i < sizeof all / sizeof all[0]; i++) {
        CHECK_EQ(panel_set(all[i], 10000), PANEL_BAD);
        CHECK_EQ(panel_set(all[i], -10000), PANEL_BAD);
        CHECK_EQ(panel_set(all[i], 0), PANEL_OK);
    }
    CHECK_EQ(panel_set("af", 256), PANEL_BAD);
    CHECK_EQ(panel_set("af", -1), PANEL_BAD);
    CHECK_EQ(panel_set("tx", 1), PANEL_BAD);
    CHECK_EQ(panel_set("power", 1), PANEL_BAD);
    CHECK_EQ(panel_set("", 1), PANEL_BAD);
    CHECK(panel_set("rit", -9990) == PANEL_OK && radio_want_rit == -9990);
    CHECK(panel_set("sql", 200) == PANEL_OK && sql == 200);
    CHECK(panel_set("mode", RADIO_DMR) == PANEL_OK && mode == RADIO_DMR);
    CHECK_EQ(panel_set("mode", RADIO_WFM), PANEL_BAD);      /* not on this band */
    CHECK_EQ(panel_set("mode", RADIO_MODES), PANEL_BAD);
    CHECK_EQ(panel_set("fil", 1), PANEL_BAD);               /* not there now */
    CHECK_EQ(panel_set("fil", 3), PANEL_BAD);
    CHECK(panel_set("pre", RADIO_ATT) == PANEL_OK && radio_want_preamp == RADIO_ATT);
    hf = 0;                             /* V/UHF: on or off */
    CHECK_EQ(panel_set("pre", RADIO_ATT), PANEL_BAD);
    CHECK_EQ(panel_set("pre", RADIO_PAMP2), PANEL_BAD);
    CHECK(panel_set("pre", RADIO_PAMP1) == PANEL_OK && radio_want_preamp == RADIO_PAMP1);
    funcs = 0;
    for (unsigned i = 4; i < 9; i++)
        CHECK_EQ(panel_set(all[i], 0), PANEL_BAD);
    check_done("panel_ctl");
}
