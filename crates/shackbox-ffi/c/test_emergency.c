/* Host check of the Emergency mode C interface the way the ShackBox
 * firmware would call it: struct layouts, the press detector and confirm
 * screen, the net list with a line-numbered error, the net log as ADIF
 * and text, the battery estimate and the ICS-213 renderer.
 *   make -C crates/shackbox-ffi/c test_emergency && ./test_emergency */
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include "shackbox_emergency.h"

static int fails;

#define CHECK(c)                                                    \
    do {                                                            \
        if (!(c)) {                                                 \
            printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, #c);     \
            fails++;                                                \
        }                                                           \
    } while (0)

static int press(uint32_t t, uint32_t len)
{
    CHECK(sbx_emg_key(t, 1) == 0);
    return sbx_emg_key(t + len, 0);
}

static void layout(void)
{
    CHECK(sizeof(struct sbx_emg_config) == 28);
    CHECK(sizeof(struct sbx_emg_effects) == 8);
    CHECK(sizeof(struct sbx_emg_error) == 8);
    CHECK(sizeof(struct sbx_emg_net) == 64);
    CHECK(offsetof(struct sbx_emg_net, name) == 12);
    CHECK(offsetof(struct sbx_emg_net, schedule) == 30);
    CHECK(offsetof(struct sbx_emg_entry, station) == 16);
}

static void activation(void)
{
    struct sbx_emg_config bad = {3, {0}, 3000, 400, 800, 15, 10000, 1000};
    CHECK(sbx_emg_init(&bad) == -1);
    struct sbx_emg_config c4 = {4, {0}, 3000, 400, 800, 15, 10000, 1000};
    CHECK(sbx_emg_init(&c4) == 0);
    CHECK(sbx_emg_state() == 0);

    /* Three taps and a hold: nothing. */
    for (uint32_t i = 0; i < 3; i++) CHECK(press(1000 + i * 300, 100) == 0);
    CHECK(press(1900, 2500) == 0);
    CHECK(sbx_emg_state() == 0);

    /* Four taps: the screen; nobody answers: it cancels. */
    int shown = 0;
    for (uint32_t i = 0; i < 4; i++) shown = press(10000 + i * 300, 100);
    CHECK(shown == 1);
    CHECK(sbx_emg_state() == 1);
    CHECK(sbx_emg_tick(10000 + 900 + 100 + 9999) == 0);
    CHECK(sbx_emg_tick(10000 + 900 + 100 + 10000) == 1);
    CHECK(sbx_emg_state() == 0);

    /* Again, confirmed (too soon first). */
    for (uint32_t i = 0; i < 4; i++) shown = press(30000 + i * 300, 100);
    CHECK(shown == 1);
    struct sbx_emg_effects fx;
    memset(&fx, 0xAA, sizeof fx);
    CHECK(sbx_emg_confirm(31000 + 100, &fx) == -2);
    CHECK(sbx_emg_confirm(31000 + 1500, &fx) == 0);
    CHECK(fx.dim_screen == 1 && fx.power_save == 1 && fx.load_net_list == 1);
    CHECK(fx.open_log == 1 && fx.show_battery == 1);
    CHECK(sbx_emg_state() == 2);
    CHECK(sbx_emg_leave() == 1);
    CHECK(sbx_emg_state() == 0);
    CHECK(sbx_emg_confirm(40000, NULL) == -1);
    CHECK(sbx_emg_init(NULL) == 0);
}

static void nets(void)
{
    const char *good =
        "# made-up nets\r\n"
        "name,freq_hz,mode,tone,offset_hz,schedule\r\n"
        "TEST VHF,146940000,FM,100.0,-600000,Sun 2000 local\r\n"
        "TEST HF,3940000,LSB,,,\r\n";
    struct sbx_emg_error err;
    CHECK(sbx_emg_nets_load((const uint8_t *)good, (uint32_t)strlen(good), &err) == 2);
    CHECK(sbx_emg_nets_count() == 2);
    struct sbx_emg_net n;
    CHECK(sbx_emg_net_get(0, &n) == 0);
    CHECK(strcmp(n.name, "TEST VHF") == 0);
    CHECK(strcmp(n.schedule, "Sun 2000 local") == 0);
    CHECK(n.freq_hz == 146940000u && n.offset_hz == -600000 && n.tone_dhz == 1000);
    CHECK(strcmp(sbx_emg_mode_name(n.mode), "FM") == 0);
    CHECK(sbx_emg_net_get(1, &n) == 0 && strcmp(sbx_emg_mode_name(n.mode), "LSB") == 0);
    CHECK(sbx_emg_net_get(2, &n) == -1);
    CHECK(strcmp(sbx_emg_mode_name(200), "") == 0);

    const char *bad =
        "name,freq_hz,mode,tone,offset_hz,schedule\n"
        "TEST VHF,146940000,FM,,,\n"
        "\n"
        "TEST SSB,7200000,USB,,-600000,\n";
    CHECK(sbx_emg_nets_load((const uint8_t *)bad, (uint32_t)strlen(bad), &err) == -1);
    CHECK(err.line == 4 && err.field == 5 && err.kind == SBX_EMG_NET_E_OFFSET_NOT_ALLOWED);
    CHECK(sbx_emg_nets_count() == 0);
}

static void netlog(void)
{
    sbx_emg_log_clear();
    sbx_emg_log_set_call("W1BAW");
    struct sbx_emg_entry e = {20261217, 155300, 146940000, 0, 0, 0, 0,
                              "k1abc", "TEST VHF", NULL};
    CHECK(sbx_emg_log_add(&e) == 1);
    e.kind = 4;
    e.station = "N1XYZ";
    e.text = "Shelter 2 needs water";
    CHECK(sbx_emg_log_add(&e) == 2);
    e.time = 246000;
    CHECK(sbx_emg_log_add(&e) == -2);
    e.time = 155400;
    e.station = "EOC";
    CHECK(sbx_emg_log_add(&e) == -3);
    e.station = "N1XYZ";
    e.kind = 9;
    CHECK(sbx_emg_log_add(&e) == -6);
    CHECK(sbx_emg_log_count() == 2);

    char buf[512];
    int n = sbx_emg_log_adif_header(buf, sizeof buf);
    CHECK(n > 0 && strstr(buf, "<EOH>") != NULL);
    n = sbx_emg_log_adif(0, buf, sizeof buf);
    CHECK(n > 0 && (size_t)n == strlen(buf));
    CHECK(strstr(buf, "<CALL:5>K1ABC") != NULL);
    CHECK(strstr(buf, "<STATION_CALLSIGN:5>W1BAW") != NULL);
    CHECK(strstr(buf, "<FREQ:10>146.940000") != NULL);
    CHECK(strstr(buf, "CHECK-IN NET=TEST VHF") != NULL);
    CHECK(sbx_emg_log_adif(0, buf, (uint32_t)n) == -2); /* no room for the NUL */
    CHECK(sbx_emg_log_adif(5, buf, sizeof buf) == -1);
    n = sbx_emg_log_text(1, buf, sizeof buf);
    CHECK(n > 0);
    CHECK(strcmp(buf, "2026-12-17 15:53:00Z GPS | #2 | TEST VHF | 146.940000 MHz FM | "
                      "N1XYZ | PRIORITY | Shelter 2 needs water\n") == 0);
    if (fails) printf("%s", buf);

    /* Fill it: the 65th is refused, nothing overwritten. */
    e.kind = 0;
    e.text = NULL;
    int last = 0;
    for (int i = 0; i < 70; i++) last = sbx_emg_log_add(&e);
    CHECK(last == -4);
    CHECK(sbx_emg_log_count() == 64);
    CHECK(sbx_emg_log_text(0, buf, sizeof buf) > 0 && strstr(buf, "K1ABC") != NULL);
    sbx_emg_log_clear();
    CHECK(sbx_emg_log_count() == 0);
}

static void battery(void)
{
    uint32_t m = 12345;
    sbx_emg_batt_reset();
    CHECK(sbx_emg_batt_estimate(&m) == 0);
    /* 1000 per mille to empty in 10 h, a sample a minute for 2 h. */
    for (uint32_t t = 0; t <= 7200; t += 60) {
        sbx_emg_batt_sample(t, (uint16_t)(1000 - t / 36));
        if (t < 900) CHECK(sbx_emg_batt_estimate(NULL) == 0);
    }
    CHECK(sbx_emg_batt_estimate(&m) == 3);
    CHECK(m >= 470 && m <= 490); /* 8 h = 480 min left */
    uint32_t s = 0;
    CHECK(sbx_emg_batt_scale(m, 650, 350, &s) == 0 && s > m);
    CHECK(sbx_emg_batt_scale(m, 0, 350, &s) == -1);
    sbx_emg_batt_sample(7300, 1000);
    CHECK(sbx_emg_batt_estimate(&m) == 1);
}

static void ics213(void)
{
    struct sbx_emg_ics213 f;
    memset(&f, 0, sizeof f);
    f.to_name = "Jane Example";
    f.to_position = "EOC Logistics Chief";
    f.from_name = "W1BAW";
    f.subject = "Supplies needed at Shelter 2";
    f.message = "Need 40 cots and 200 bottles of water by 2000 local.";
    f.date = 20261217;
    f.time = 1553;
    static char out[4096];
    struct sbx_emg_error err;
    int n = sbx_emg_ics213_render(&f, 40, 1, out, sizeof out, &err);
    CHECK(n > 0 && (size_t)n == strlen(out));
    CHECK(strstr(out, "ICS 213 GENERAL MESSAGE\r\n") == out);
    CHECK(strstr(out, "4. Subject: Supplies needed at Shelter 2\r\n") != NULL);
    CHECK(strstr(out, "END ICS 213\r\n") != NULL);
    for (char *l = out; *l;) {
        char *e = strstr(l, "\r\n");
        if (!e) break;
        CHECK(e - l <= 40);
        l = e + 2;
    }
    CHECK(sbx_emg_ics213_render(&f, 30, 1, out, sizeof out, &err) == -2);
    CHECK(sbx_emg_ics213_render(&f, 64, 1, out, 20, &err) == -3);
    f.subject = NULL;
    CHECK(sbx_emg_ics213_render(&f, 64, 1, out, sizeof out, &err) == -1);
    CHECK(err.field == 4 && err.kind == 1);
    f.subject = "x";
    f.time = 2460;
    CHECK(sbx_emg_ics213_render(&f, 64, 1, out, sizeof out, &err) == -1);
    CHECK(err.field == 6 && err.kind == 2);
    f.time = 1553;
    f.subject = "a subject far longer than the sixty characters the form allows here";
    CHECK(sbx_emg_ics213_render(&f, 64, 1, out, sizeof out, &err) == -1);
    CHECK(err.field == 4 && err.kind == 4);
}

int main(void)
{
    layout();
    activation();
    nets();
    netlog();
    battery();
    ics213();
    if (fails) {
        printf("test_emergency: %d FAILED\n", fails);
        return 1;
    }
    printf("test_emergency: all passed\n");
    return 0;
}
