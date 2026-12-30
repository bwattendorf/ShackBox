/* hs_set.c: the hotspot's SETUP fields into the settings' hsx_* bytes,
 * each checked; the password taken but never shown. Hosts and passwords
 * are made up. */
#include "host.h"
#include "../app/hs_set.c"

/* SETUP's third page: FIXED and one network unless exactly told */
static void links_page(void)
{
    struct settings s;
    struct hs_cfg c;
    char t[16];

    memset(&s, 0, sizeof s);
    hs_set_text(&s, HSF_RF_AUTO, t, sizeof t);
    CHECK_STR(t, "FIXED");
    hs_set_text(&s, HSF_LINKS, t, sizeof t);
    CHECK_STR(t, "1");
    hs_set_next(&s, HSF_RF_AUTO);
    CHECK_EQ(s.hsx_rf_auto, HSX_RF_AUTO);
    hs_set_text(&s, HSF_RF_AUTO, t, sizeof t);
    CHECK_STR(t, "AUTO");
    hs_set_cfg(&s, 1, 0, &c);
    CHECK_EQ(c.rf_auto, 1);
    CHECK_EQ(c.tx_unlocked, 0);
    hs_set_next(&s, HSF_RF_AUTO);
    CHECK_EQ(s.hsx_rf_auto, 0);
    s.hsx_rf_auto = 1;                          /* a stray byte: FIXED */
    s.hsx_links = 3;                            /* and one network */
    hs_set_text(&s, HSF_RF_AUTO, t, sizeof t);
    CHECK_STR(t, "FIXED");
    hs_set_text(&s, HSF_LINKS, t, sizeof t);
    CHECK_STR(t, "1");
    hs_set_next(&s, HSF_LINKS);
    CHECK_EQ(s.hsx_links, HSX_LINKS_2);
    hs_set_text(&s, HSF_LINKS, t, sizeof t);
    CHECK_STR(t, "2");
    hs_set_next(&s, HSF_LINKS);
    CHECK_EQ(s.hsx_links, HSX_LINKS_3);
    hs_set_text(&s, HSF_LINKS, t, sizeof t);
    CHECK_STR(t, "3");
    hs_set_next(&s, HSF_LINKS);
    CHECK_EQ(s.hsx_links, 0);
    /* TX POWER: 1 % first and for any bad byte, then Max TX Power's steps */
    static const uint8_t bad[] = { 0, 101, 0x5A + 100, 0xFF };
    static const uint8_t steps[] = { 2, 5, 10, 25, 50, 100, 1 };

    for (unsigned i = 0; i < sizeof bad; i++) {
        s.hsx_tx_pct = bad[i];
        hs_set_text(&s, HSF_POWER, t, sizeof t);
        CHECK_STR(t, "1%");
    }
    for (unsigned i = 0; i < sizeof steps; i++) {
        hs_set_next(&s, HSF_POWER);
        CHECK_EQ(s.hsx_tx_pct, steps[i]);
    }
    s.hsx_tx_pct = 25;
    hs_set_text(&s, HSF_POWER, t, sizeof t);
    CHECK_STR(t, "25%");
    CHECK_STR(hs_set_name(HSF_POWER), "TX POWER");
    CHECK_STR(hs_set_name(HSF_RF_AUTO), "RF MODE");
    CHECK_STR(hs_set_name(HSF_LINKS), "NETWORKS");
    CHECK(hs_set_cycles(HSF_RF_AUTO) && hs_set_cycles(HSF_LINKS));
    /* the two older pages are as they were: 12 keys each */
    CHECK_EQ(HSF_LINKS_FIRST - HSF_RF_FIRST, HSF_PAGE_N);
    CHECK_EQ(HSF_RF_FIRST, HSF_PAGE_N);
}

/* DV GW's REFL, MOD, HOST (issue #105): each network its own fields, never
 * D-STAR's; and what a key opens changes nothing that links or transmits */
static void net_keys(void)
{
    static const struct { int net, refl, refl_f, mod, mod_f; } n[] = {
        { HSN_DMR, HSD_TYPE, HSF_TG, HSD_NOTHING, HSF_N }, { HSN_YSF, HSD_LIST, HSF_N, HSD_NOTHING, HSF_N },
        { HSN_M17, HSD_LIST, HSF_N, HSD_NEXT, HSF_MOD },   { HSN_P25, HSD_LIST, HSF_N, HSD_NOTHING, HSF_N },
        { HSN_NXDN, HSD_LIST, HSF_N, HSD_NOTHING, HSF_N },
    };
    static struct settings s;
    int f;

    CHECK_EQ(hs_key_does(HSN_DEXTRA, HSK_REFL, &f), HSD_REF);
    CHECK_EQ(hs_key_does(HSN_DEXTRA, HSK_MOD, &f), HSD_REF_MOD);
    CHECK_EQ(hs_key_does(HSN_DEXTRA, HSK_HOST, &f), HSD_REF_HOST);
    for (unsigned i = 0; i < sizeof n / sizeof n[0]; i++) {
        CHECK_EQ(hs_key_does(n[i].net, HSK_REFL, &f), n[i].refl);
        CHECK_EQ(f, n[i].refl_f);
        CHECK_EQ(hs_key_does(n[i].net, HSK_MOD, &f), n[i].mod);
        CHECK_EQ(f, n[i].mod_f);
        CHECK_EQ(hs_key_does(n[i].net, HSK_HOST, &f), HSD_TYPE);
        CHECK_EQ(f, HSF_SERVER);
        CHECK(!hs_set_cycles(HSF_SERVER) && !hs_set_cycles(HSF_TG) && hs_set_cycles(HSF_MOD));
        memset(&s, 0, sizeof s);
        s.hsx_net = (uint8_t)n[i].net;
        CHECK_EQ(hs_set_net(&s), n[i].net);
    }
    memset(&s, 0, sizeof s);
    CHECK_EQ(hs_set_net(&s), HSN_DEXTRA);
    s.hsx_net = 77;
    CHECK_EQ(hs_set_net(&s), HSN_DEXTRA);
}

int main(void)
{
    links_page();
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

    /* NET cycles DExtra, DMR, YSF, M17, P25, NXDN, DExtra; a bad byte to DMR */
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_DMR);
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_YSF);
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_M17);
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_P25);
    hs_set_text(&s, HSF_NET, t, sizeof t);
    CHECK_STR(t, "P25");
    hs_set_next(&s, HSF_NET);
    CHECK_EQ(s.hsx_net, HSN_NXDN);
    hs_set_text(&s, HSF_NET, t, sizeof t);
    CHECK_STR(t, "NXDN");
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
    /* under 4 characters the log could not hide it (log.h LOG_SECRET_MIN) */
    CHECK(hs_set_field(&s, HSF_PASS, "a") != 0);
    CHECK(hs_set_field(&s, HSF_PASS, "abc") != 0);
    CHECK_STR(s.hsx_pass, "fake-Pass#1");
    CHECK(hs_set_field(&s, HSF_PASS, "abcd") == 0);
    CHECK_STR(s.hsx_pass, "abcd");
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
    CHECK(hs_set_field(&s, HSF_TG, "9990P") == 0);      /* a parrot's private call */
    CHECK_EQ((int)settings_hsx_tg_id(&s), 9990);
    CHECK_EQ(settings_hsx_tg_private(&s), 1);
    hs_set_text(&s, HSF_TG, t, sizeof t);
    CHECK_STR(t, "9990P");
    CHECK(hs_set_field(&s, HSF_TG, "P") != 0);
    CHECK(hs_set_field(&s, HSF_TG, "0P") != 0);
    CHECK(hs_set_field(&s, HSF_TG, "16776416P") != 0);
    CHECK(hs_set_field(&s, HSF_TG, "91PP") != 0);
    CHECK(hs_set_field(&s, HSF_TG, "000000000000091") != 0);
    CHECK_EQ((int)settings_hsx_tg_id(&s), 9990);        /* a bad one changes nothing */
    CHECK(hs_set_field(&s, HSF_TG, "91") == 0);
    CHECK_EQ(settings_hsx_tg_private(&s), 0);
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

    /* the RF page: the six bytes that had no key (HOTSPOT_FULL.md) */
    {
        struct hs_cfg c;
        static struct settings z;

        memset(&z, 0, sizeof z);        /* an older file, or a reset */
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.on, 1);
        CHECK_EQ(c.rf_modes, 0);        /* no RF mode answered */
        CHECK_EQ(c.relay, 0);
        CHECK_EQ(c.rf_tx, 0);
        CHECK_EQ(c.net, HSN_DEXTRA);
        CHECK_EQ(c.rf_tx_mode, HSM_DSTAR);
        CHECK_EQ(c.tx_unlocked, 0);
        CHECK_EQ(hs_set_hang_ms(&z), 1000 * 1 + 2000);  /* 3 s */
        CHECK_EQ(hs_set_tot_s(&z), 120);
        for (int f = HSF_RF_FIRST; f < HSF_N; f++) {
            CHECK(hs_set_cycles(f));
            CHECK(hs_set_field(&z, f, "1") != 0);       /* never typed */
            CHECK(hs_set_name(f)[0] != 0);
        }
        CHECK(!hs_set_cycles(HSF_SERVER));
        CHECK(!hs_set_cycles(HSF_PASS));
        CHECK(hs_set_cycles(HSF_NET));
        CHECK_EQ(HSF_LINKS_FIRST - HSF_RF_FIRST <= HSF_PAGE_N, 1);
        CHECK_EQ(HSF_N - HSF_LINKS_FIRST, 4);       /* LINKS: three keys, the lines under them */
        CHECK_EQ(HSF_RF_FIRST <= HSF_PAGE_N, 1);
        hs_set_text(&z, HSF_RF_DMR, t, sizeof t);
        CHECK_STR(t, "OFF");
        hs_set_text(&z, HSF_RELAY, t, sizeof t);
        CHECK_STR(t, "OFF");
        hs_set_text(&z, HSF_RFTX, t, sizeof t);
        CHECK_STR(t, "OFF");
        hs_set_text(&z, HSF_TXMODE, t, sizeof t);
        CHECK_STR(t, "D-STAR");
        hs_set_text(&z, HSF_TOT, t, sizeof t);
        CHECK_STR(t, "2 min");
        hs_set_text(&z, HSF_HANG, t, sizeof t);
        CHECK_STR(t, "3 s");
        hs_set_text(&z, HSF_XCODE, t, sizeof t);
        CHECK_STR(t, "OFF");            /* off for a new or old settings file */
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.xcode, 0);
        /* each mode its own bit */
        hs_set_next(&z, HSF_RF_DMR);
        hs_set_next(&z, HSF_RF_DSTAR);
        CHECK_EQ(z.hsx_rf_modes, HSM_BIT(HSM_DMR) | HSM_BIT(HSM_DSTAR));
        hs_set_text(&z, HSF_RF_DMR, t, sizeof t);
        CHECK_STR(t, "ON");
        hs_set_next(&z, HSF_RF_DMR);
        CHECK_EQ(z.hsx_rf_modes, HSM_BIT(HSM_DSTAR));
        z.hsx_rf_modes = 0xFF;          /* bits past M17, but FM IN's, never reach the core */
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.rf_modes, HSM_RF_ALL);
        hs_set_next(&z, HSF_FM);        /* FM IN: its own bit, the others stay, and theirs leave it */
        CHECK_EQ(z.hsx_rf_modes, HSM_ALL);
        hs_set_text(&z, HSF_FM, t, sizeof t);
        CHECK_STR(t, "OFF");
        hs_set_next(&z, HSF_FM);
        hs_set_next(&z, HSF_RF_M17);
        hs_set_text(&z, HSF_FM, t, sizeof t);
        CHECK_STR(t, "ON");
        CHECK_EQ(z.hsx_rf_modes, HSM_RF_ALL & ~HSM_BIT(HSM_M17));
        z.hsx_rf_modes = HSM_BIT(HSM_DSTAR);
        /* RELAY, RF TX: on only when exactly 1 */
        hs_set_next(&z, HSF_RELAY);
        hs_set_next(&z, HSF_RFTX);
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.relay, 1);
        CHECK_EQ(c.rf_tx, 1);
        CHECK_EQ(c.tx_unlocked, 0);     /* the lock is the build's and the console's, never a setting */
        z.hsx_relay = 2;
        z.hsx_rf_tx = 0xFF;
        hs_set_cfg(&z, 1, 1, &c);
        CHECK_EQ(c.relay, 0);
        CHECK_EQ(c.rf_tx, 0);
        CHECK_EQ(c.tx_unlocked, 1);
        hs_set_cfg(&z, 0, 1, &c);
        CHECK_EQ(c.on, 0);
        /* TX MODE: DMR, YSF, NXDN, M17, D-STAR; never P25; bad byte DMR */
        z.hsx_tx_mode = HSM_DSTAR;
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_DMR);
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_YSF);
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_NXDN);
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_M17);
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_DSTAR);
        z.hsx_tx_mode = HSM_P25;
        CHECK_EQ(hs_set_tx_mode(&z), HSM_DMR);
        z.hsx_tx_mode = 77;
        CHECK_EQ(hs_set_tx_mode(&z), HSM_DMR);
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.rf_tx_mode, HSM_DMR);
        hs_set_text(&z, HSF_TXMODE, t, sizeof t);
        CHECK_STR(t, "DMR");
        /* XCODE: ON only when exactly HSX_XCODE_ON (0x5A, byte 870); P25
           on the air only with it (no P25 network: always transcoded).
           The 1 that meant ON on the hs-transcode branch (byte 864) is OFF,
           and so is every other byte but 0x5A */
        {
            static const uint8_t not_on[] = { 1, 2, 0x5B, 0xA5, 0xFF };

            for (int k = 0; k < (int)sizeof not_on; k++) {
                z.hsx_xcode = not_on[k];
                hs_set_text(&z, HSF_XCODE, t, sizeof t);
                CHECK_STR(t, "OFF");
                hs_set_cfg(&z, 1, 1, &c);
                CHECK_EQ(c.xcode, 0);
                z.hsx_tx_mode = HSM_P25;
                CHECK_EQ(hs_set_tx_mode(&z), HSM_DMR);
                z.hsx_tx_mode = HSM_DMR;
                hs_set_next(&z, HSF_XCODE);     /* a tap from a stray byte: ON, the real value */
                CHECK_EQ(z.hsx_xcode, HSX_XCODE_ON);
            }
            z.hsx_xcode = 0;
        }
        hs_set_next(&z, HSF_XCODE);
        CHECK_EQ(z.hsx_xcode, HSX_XCODE_ON);
        CHECK_EQ(z.hsx_xcode, 0x5A);
        hs_set_text(&z, HSF_XCODE, t, sizeof t);
        CHECK_STR(t, "ON");
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.xcode, 1);
        z.hsx_tx_mode = HSM_M17;
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_DSTAR);
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_P25);
        CHECK_EQ(hs_set_tx_mode(&z), HSM_P25);
        hs_set_next(&z, HSF_TXMODE);        /* FM OUT, decoded to sound: with XCODE too */
        CHECK_EQ(z.hsx_tx_mode, HSM_FM);
        CHECK_EQ(hs_set_tx_mode(&z), HSM_FM);
        z.hsx_xcode = 0;
        CHECK_EQ(hs_set_tx_mode(&z), HSM_DMR);
        z.hsx_xcode = HSX_XCODE_ON;
        hs_set_next(&z, HSF_TXMODE);
        CHECK_EQ(z.hsx_tx_mode, HSM_DMR);
        z.hsx_tx_mode = HSM_P25;
        hs_set_next(&z, HSF_XCODE);     /* XCODE off again: P25 read as DMR */
        CHECK_EQ(z.hsx_xcode, 0);
        CHECK_EQ(hs_set_tx_mode(&z), HSM_DMR);
        z.hsx_xcode = 2;
        CHECK_EQ(hs_set_tx_mode(&z), HSM_DMR);
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.xcode, 0);
        z.hsx_xcode = 0;
        z.hsx_tx_mode = HSM_DMR;
        /* TOT 1 or 2 min (tx_guard's 2 min a call above it) */
        hs_set_next(&z, HSF_TOT);
        CHECK_EQ(z.hsx_tot_min, 1);
        CHECK_EQ(hs_set_tot_s(&z), 60);
        hs_set_next(&z, HSF_TOT);
        CHECK_EQ(hs_set_tot_s(&z), 120);
        z.hsx_tot_min = 9;
        CHECK_EQ(hs_set_tot_s(&z), 120);
        /* HANG 1..20 s through the list, wrapping; a bad byte 3 s */
        z.hsx_hang_s = 0;
        hs_set_next(&z, HSF_HANG);
        CHECK_EQ(z.hsx_hang_s, 4);
        z.hsx_hang_s = 20;
        hs_set_next(&z, HSF_HANG);
        CHECK_EQ(z.hsx_hang_s, 1);
        CHECK_EQ(hs_set_hang_ms(&z), 1000);
        z.hsx_hang_s = 7;               /* not on the list: kept, the next above */
        CHECK_EQ(hs_set_hang_ms(&z), 7000);
        hs_set_next(&z, HSF_HANG);
        CHECK_EQ(z.hsx_hang_s, 8);
        z.hsx_hang_s = 21;
        CHECK_EQ(hs_set_hang_ms(&z), 3000);
        /* NET into the core */
        z.hsx_net = HSN_DMR;
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.net, HSN_DMR);
        z.hsx_net = 99;
        hs_set_cfg(&z, 1, 0, &c);
        CHECK_EQ(c.net, HSN_DEXTRA);
    }
    net_keys();
    return check_done("test_hs_set");
}
