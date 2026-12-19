/* hs_set.c: the hotspot's SETUP fields into the settings' hsx_* bytes,
 * each checked; the password taken but never shown. Hosts and passwords
 * are made up. */
#include "host.h"
#include "../app/hs_set.c"

int main(void)
{
    static struct settings s;
    char t[80];

    memset(&s, 0, sizeof s);
    /* a file from before: all 0, shown as the defaults */
    hs_set_text(&s, HSF_NET, t, sizeof t);
    CHECK_STR(t, "DExtra");
    hs_set_text(&s, HSF_SERVER, t, sizeof t);
    CHECK_STR(t, "(none)");
    hs_set_text(&s, HSF_PASS, t, sizeof t);
    CHECK_STR(t, "(none)");
    hs_set_text(&s, HSF_PORT, t, sizeof t);
    CHECK_STR(t, "(its own)");
    hs_set_text(&s, HSF_SLOT, t, sizeof t);
    CHECK_STR(t, "TS2");
    hs_set_text(&s, HSF_CC, t, sizeof t);
    CHECK_STR(t, "1");
    hs_set_text(&s, HSF_MOD, t, sizeof t);
    CHECK_STR(t, "A");
    hs_set_text(&s, HSF_FREQ, t, sizeof t);
    CHECK_STR(t, "(none)");

    /* NET cycles DExtra, DMR, YSF, M17, DExtra; a bad byte to DMR */
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_DMR);
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_YSF);
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_M17);
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, 0);
    s.hsx_net = 200;
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_DMR);
    hs_set_text(&s, HSF_NET, t, sizeof t);
    CHECK_STR(t, "DMR");
    /* SLOT, CC, MODULE */
    hs_set_next(&s, HSF_SLOT);
    CHECK_EQ(s.hsx_slot, 1);
    hs_set_next(&s, HSF_SLOT);
    CHECK_EQ(s.hsx_slot, 2);
    for (int i = 0; i < 14; i++)
        hs_set_next(&s, HSF_CC);
    CHECK_EQ(s.hsx_cc, 15);
    hs_set_next(&s, HSF_CC);
    CHECK_EQ(s.hsx_cc, 1);
    s.hsx_mod = 'Z';
    hs_set_next(&s, HSF_MOD);
    CHECK_EQ(s.hsx_mod, 'A');

    /* SERVER */
    CHECK(hs_set_field(&s, HSF_SERVER, "dmr.example.net") == 0);
    CHECK_STR(s.hsx_host, "dmr.example.net");
    CHECK(hs_set_field(&s, HSF_SERVER, "bad host") != 0);
    CHECK_STR(s.hsx_host, "dmr.example.net");               /* kept */
    CHECK(hs_set_field(&s, HSF_SERVER, "a.very.long.host.name.example.net.longer") != 0);
    CHECK(hs_set_field(&s, HSF_SERVER, "") == 0);
    CHECK_EQ(s.hsx_host[0], 0);
    /* PORT */
    CHECK(hs_set_field(&s, HSF_PORT, "62031") == 0);
    CHECK_EQ(s.hsx_port, 62031);
    CHECK(hs_set_field(&s, HSF_PORT, "65536") != 0);
    CHECK(hs_set_field(&s, HSF_PORT, "12a") != 0);
    CHECK_EQ(s.hsx_port, 62031);
    CHECK(hs_set_field(&s, HSF_PORT, "") == 0);
    CHECK_EQ(s.hsx_port, 0);
    /* PASSWORD: taken, never shown */
    CHECK(hs_set_field(&s, HSF_PASS, "fake-Pass#1") == 0);
    CHECK_STR(s.hsx_pass, "fake-Pass#1");
    hs_set_text(&s, HSF_PASS, t, sizeof t);
    CHECK_STR(t, "********");
    CHECK(hs_set_field(&s, HSF_PASS, "has space") != 0);
    CHECK(hs_set_field(&s, HSF_PASS, "123456789012345678901234") != 0);    /* 24: no room for the 0 */
    CHECK_STR(s.hsx_pass, "fake-Pass#1");
    CHECK(hs_set_field(&s, HSF_PASS, "12345678901234567890123") == 0);     /* 23 */
    CHECK_EQ(s.hsx_pass[23], 0);
    CHECK(hs_set_field(&s, HSF_PASS, "") == 0);
    hs_set_text(&s, HSF_PASS, t, sizeof t);
    CHECK_STR(t, "(none)");
    for (unsigned i = 0; i < sizeof s.hsx_pass; i++)
        CHECK_EQ(s.hsx_pass[i], 0);                          /* nothing of the old one left */
    /* OPTIONS */
    CHECK(hs_set_field(&s, HSF_OPTS, "TS2=91,3100;DIAL=0") == 0);
    hs_set_text(&s, HSF_OPTS, t, sizeof t);
    CHECK_STR(t, "TS2=91,3100;DIAL=0");
    CHECK(hs_set_field(&s, HSF_OPTS, "tab\there") != 0);
    /* ESSID */
    CHECK(hs_set_field(&s, HSF_ESSID, "7") == 0);
    CHECK_EQ(s.hsx_essid, 7);
    CHECK(hs_set_field(&s, HSF_ESSID, "100") != 0);
    /* FREQ */
    CHECK(hs_set_field(&s, HSF_FREQ, "446.5") == 0);
    CHECK_EQ((int)s.hsx_rx_hz, 446500000);
    hs_set_text(&s, HSF_FREQ, t, sizeof t);
    CHECK_STR(t, "446.500000");
    CHECK(hs_set_field(&s, HSF_FREQ, "433.0625") == 0);
    CHECK_EQ((int)s.hsx_rx_hz, 433062500);
    CHECK(hs_set_field(&s, HSF_FREQ, "4.4.5") != 0);
    CHECK(hs_set_field(&s, HSF_FREQ, "5000") != 0);
    CHECK(hs_set_field(&s, HSF_FREQ, ".5") != 0);
    CHECK(hs_set_field(&s, HSF_FREQ, "") == 0);
    CHECK_EQ((int)s.hsx_rx_hz, 0);
    /* not typed */
    CHECK(hs_set_field(&s, HSF_NET, "DMR") != 0);
    CHECK_STR(hs_set_name(HSF_PASS), "PASSWORD");
    CHECK_STR(hs_set_name(HSF_N), "");
    /* TG: Network Terminal's DMR talk group; none until typed */
    CHECK_STR(hs_set_name(HSF_TG), "TG");
    s.hsx_tg = 0;
    hs_set_text(&s, HSF_TG, t, sizeof t);
    CHECK_STR(t, "(none)");
    CHECK(hs_set_field(&s, HSF_TG, "91") == 0);
    CHECK_EQ((int)s.hsx_tg, 91);
    hs_set_text(&s, HSF_TG, t, sizeof t);
    CHECK_STR(t, "91");
    CHECK(hs_set_field(&s, HSF_TG, "16776415") == 0);
    CHECK(hs_set_field(&s, HSF_TG, "16776416") != 0);
    CHECK_EQ((int)s.hsx_tg, 16776415);
    CHECK(hs_set_field(&s, HSF_TG, "3100a") != 0);
    CHECK(hs_set_field(&s, HSF_TG, "") == 0);
    CHECK_EQ((int)s.hsx_tg, 0);
    s.hsx_tg = 0xFFFFFFFFu;             /* out of range in the file: none */
    hs_set_text(&s, HSF_TG, t, sizeof t);
    CHECK_STR(t, "(none)");
    s.hsx_tg = 0;
    /* POSITION: NONE by default (and for any byte but 1), GPS when chosen;
       the GPS's position only with a fix, in range */
    {
        int32_t la = 1, lo = 1;

        CHECK_STR(hs_set_name(HSF_POS), "POSITION");
        s.hsx_pos = 0;
        hs_set_text(&s, HSF_POS, t, sizeof t);
        CHECK_STR(t, "NONE");
        CHECK_EQ(hs_set_position(&s, 1, 45500000, -73600000, &la, &lo), 0);
        CHECK_EQ(la, 0);
        CHECK_EQ(lo, 0);
        s.hsx_pos = 0xFF;               /* an older file's padding */
        hs_set_text(&s, HSF_POS, t, sizeof t);
        CHECK_STR(t, "NONE");
        CHECK_EQ(hs_set_position(&s, 1, 45500000, -73600000, &la, &lo), 0);
        hs_set_next(&s, HSF_POS);       /* 0xFF -> GPS: the press chose it */
        CHECK_EQ(s.hsx_pos, 1);
        hs_set_text(&s, HSF_POS, t, sizeof t);
        CHECK_STR(t, "GPS");
        CHECK_EQ(hs_set_position(&s, 1, 45500000, -73600000, &la, &lo), 1);
        CHECK_EQ(la, 45500000);
        CHECK_EQ(lo, -73600000);
        CHECK_EQ(hs_set_position(&s, 0, 45500000, -73600000, &la, &lo), 0);   /* no fix: none */
        CHECK_EQ(la, 0);
        CHECK_EQ(lo, 0);
        CHECK_EQ(hs_set_position(&s, 1, 95000000, 0, &la, &lo), 0);           /* out of range: none */
        hs_set_next(&s, HSF_POS);
        CHECK_EQ(s.hsx_pos, 0);
        CHECK(hs_set_field(&s, HSF_POS, "GPS") != 0);                         /* cycled, not typed */
    }
    /* nothing here turns RF transmit or RELAY on */
    CHECK_EQ(s.hsx_rf_tx, 0);
    CHECK_EQ(s.hsx_relay, 0);
    return check_done("test_hs_set");
}
