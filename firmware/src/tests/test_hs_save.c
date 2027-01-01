/* DV GW's SAVED list (app/hs_save.c, #268) */
#include "host.h"
#include "lib.h"
#include "hs_core.h"
#include "hs_save.h"
#include "hs_set.h"

static struct settings s, was;
static struct hs_saved list[HS_SAVED_MAX], back[HS_SAVED_MAX], v;
static char text[HS_SAVED_FILE];

static int holds(const char *t, const char *w)
{
    for (; *t; t++)
        if (!strncmp(t, w, strlen(w)))
            return 1;
    return 0;
}

static void dmr(const char *host, const char *tg)
{
    memset(&s, 0, sizeof s);
    for (int i = 0; i < 16 && hs_set_net(&s) != HSN_DMR; i++)
        hs_set_next(&s, HSF_NET);
    CHECK(!hs_set_field(&s, HSF_SERVER, host));
    CHECK(!hs_set_field(&s, HSF_PORT, "62031"));
    CHECK(!hs_set_field(&s, HSF_TG, tg));
    CHECK(!hs_set_field(&s, HSF_ESSID, "7"));
    CHECK(!hs_set_field(&s, HSF_OPTS, "TS2=91;x|y"));
    CHECK(!hs_set_field(&s, HSF_PASS, "secretpw"));
    s.hsx_cc = 3;
    s.hsx_slot = 1;
}

int main(void)
{
    char t[80];
    int bad, n;

    dmr("a.example.net", "9990P");
    CHECK_EQ(hs_saved_take(&s, "  Par|rot ", &v), 0);
    CHECK_STR(v.name, "Parrot");
    hs_saved_text(&v, t, sizeof t);
    CHECK_STR(t, "DMR  a.example.net  ID 9990");
    CHECK_EQ(n = hs_saved_put(list, 0, &v), 1);
    dmr("b.example.net", "91");
    CHECK_EQ(hs_saved_take(&s, "Home", &v), 0);
    CHECK_EQ(n = hs_saved_put(list, n, &v), 2);
    CHECK_EQ(n = hs_saved_put(list, n, &v), 2);         /* the same name: in its place */
    memset(&s, 0, sizeof s);            /* D-STAR */
    CHECK_EQ(hs_saved_take(&s, "none yet", &v), -1);    /* no reflector */
    memcpy(s.hs_ref, "XRF012", 7);
    s.hs_mod = 'C';
    CHECK_EQ(hs_saved_take(&s, "Star", &v), 0);
    CHECK_EQ(hs_saved_take(&s, " ", &v), -1);
    CHECK_EQ(hs_saved_take(&s, "#x", &v), -1);
    CHECK_EQ(hs_saved_take(&s, "Star", &v), 0);
    CHECK_EQ(n = hs_saved_put(list, n, &v), 3);

    /* written and read back the same; never a password in it */
    CHECK(hs_saved_write(list, n, text, sizeof text) > 0);
    CHECK(!holds(text, "secretpw"));
    CHECK_EQ(hs_saved_read(text, back, &bad), 3);
    CHECK_EQ(bad, 0);
    CHECK(!memcmp(list, back, 3 * sizeof list[0]));
    CHECK_EQ(hs_saved_write(list, n, text, 120), -1);

    /* taken: the network's fields, and nothing of the transmitter */
    dmr("c.example.net", "");
    s.hsx_rf_tx = 1, s.hsx_relay = 1, s.hsx_rx_hz = 446500000, s.hsx_rf_modes = 0x2A, s.hsx_tx_mode = 2, s.hsx_tx_pct = 9;
    was = s;
    CHECK(!hs_saved_use(&s, &list[0]));
    CHECK(!strcmp(s.hsx_host, "a.example.net") && s.hsx_tg == (9990 | HSX_TG_PRIVATE) && s.hsx_cc == 3 && s.hsx_essid == 7);
    CHECK_STR(s.hsx_opts, "TS2=91;x|y");
    CHECK(hs_saved_is(&s, &list[0]) && !hs_saved_is(&s, &list[1]) && !hs_saved_is(&s, &list[2]));
    CHECK(s.hsx_rf_tx == 1 && s.hsx_relay == 1 && s.hsx_rx_hz == was.hsx_rx_hz && s.hsx_rf_modes == was.hsx_rf_modes &&
          s.hsx_tx_mode == was.hsx_tx_mode && s.hsx_tx_pct == was.hsx_tx_pct);
    CHECK(!memcmp(s.hsx_pass, was.hsx_pass, sizeof s.hsx_pass) && s.hsx_pass_srv == was.hsx_pass_srv);    /* still c.example.net's */
    s.hsx_rf_tx = 0;
    CHECK(!hs_saved_use(&s, &list[2]));
    CHECK(hs_set_net(&s) == HSN_DEXTRA && !strcmp(s.hs_ref, "XRF012") && s.hs_mod == 'C' && !s.hsx_rf_tx);
    CHECK(hs_saved_is(&s, &list[2]));

    /* a line that cannot be used: counted, not taken */
    CHECK_EQ(hs_saved_read("# note\n\nA|DMR|a.net|0|91|A|2|1|0||\r\nB|FOO|a.net|0|91|A|2|1|0||\nC|DMR|a b|0|91|A|2|1|0||\n"
                           "D|DMR|a.net|70000|91|A|2|1|0||\nE|DMR|a.net|0|P|A|2|1|0||\nF|DExtra|REF001|0||A|2|1|0||\n"
                           "a name that is too long|DMR|a.net|0|91|A|2|1|0||\nshort|DMR\n", back, &bad), 1);
    CHECK_EQ(bad, 7);
    CHECK_STR(back[0].name, "A");

    /* full */
    dmr("a.example.net", "1");
    n = 0;
    for (int i = 0; i < HS_SAVED_MAX; i++) {
        format(t, sizeof t, "n%d", i);
        CHECK_EQ(hs_saved_take(&s, t, &v), 0);
        n = hs_saved_put(list, n, &v);
    }
    CHECK_EQ(n, HS_SAVED_MAX);
    CHECK_EQ(hs_saved_take(&s, "more", &v), 0);
    CHECK_EQ(hs_saved_put(list, n, &v), -1);
    for (int i = 0; i < n; i++) {       /* the longest there can be: they fit the file */
        memset(list[i].name, 'N', HS_SAVED_NAME);
        memset(list[i].server, 'a', sizeof list[i].server - 1);
        memset(list[i].host, 'b', sizeof list[i].host - 1);
        memset(list[i].opts, 'c', sizeof list[i].opts - 1);
        list[i].port = 65535, list[i].tg = 16776415 | HSX_TG_PRIVATE;
    }
    CHECK(hs_saved_write(list, n, text, sizeof text) > 0);
    CHECK_EQ(hs_saved_read(text, back, &bad), n);
    return check_done("test_hs_save");
}
