/* Transverters (app/xvert.c): the card's list, the frequencies on the air,
 * the transmit limits. */
#include <stdio.h>
#include <string.h>
#include "host.h"
#include "../app/xvert.h"

static struct xvert l[XVERT_MAX];
static int bad, why;

static int parse(const char *s) { return xvert_parse(s, (uint32_t)strlen(s), l, &bad, &why); }

static void refused(const char *s, int w)
{
    CHECK_EQ(parse(s), 0);
    CHECK_EQ(bad, 1);
    CHECK_EQ(why, w);
}

static int text_is(int64_t hz, const char *want)
{
    char t[32];

    xvert_text(t, sizeof t, hz);
    return !strcmp(t, want);
}

int main(void)
{
    uint32_t tx = 0;

    /* EA5SW's own file, Windows line ends */
    CHECK_EQ(parse("name,rx_vfo,tx_vfo,if_rx_hz,lo_rx_hz,rx_high_side,if_tx_hz,tx_if_min_hz,tx_if_max_hz,lo_tx_hz,"
                   "tx_high_side,link_rx_tx,duplex_hz,max_tx_pct\r\n"
                   "QO-100-70R-2T,A,B,432500000,10057000000,0,144500000,144000000,146000000,2255500000,0,1,-8089500000,10\r\n"
                   "QO-100-2R-70T,A,B,144500000,10345000000,0,432500000,430000000,440000000,1968000000,0,1,-8089500000,10\r\n"), 2);
    CHECK_EQ(bad, 0);
    CHECK(!strcmp(l[0].name, "QO-100-70R-2T") && l[0].max_pct == 10);
    /* the issue's example: 144.750 and 432.250 are 10489.750 and 2400.250 */
    CHECK(xvert_rx_air(&l[1], 144750000) == 10489750000ll);
    CHECK(xvert_tx_air(&l[1], 432250000) == 2400250000ll);
    CHECK(xvert_tx_for(&l[1], 144750000, &tx) && tx == 432250000);
    CHECK(xvert_tx_for(&l[0], 432510010, &tx) && tx == 144510010);
    CHECK(xvert_split(&l[0]) && xvert_split(&l[1]));
    CHECK(text_is(10489750000ll, "10489.750.00 MHz") && text_is(2400250019ll, "2400.250.01 MHz") && text_is(0, "---"));
    /* followed past its limit: none, not the limit */
    CHECK(!xvert_tx_for(&l[0], 431900000, &tx));
    /* what may go out */
    CHECK_EQ(xvert_may_tx(&l[0], 144500000, 10), XVERT_OK);
    CHECK_EQ(xvert_may_tx(&l[0], 144500000, 11), XVERT_TX_POWER);
    CHECK_EQ(xvert_may_tx(&l[0], 144500000, -1), XVERT_TX_POWER);
    CHECK_EQ(xvert_may_tx(&l[0], 143999999, 1), XVERT_TX_LIMITS);
    CHECK_EQ(xvert_may_tx(&l[0], 146000001, 1), XVERT_TX_LIMITS);
    CHECK_EQ(xvert_may_tx(&l[0], 432500000, 1), XVERT_TX_LIMITS);

    /* one band for both: 23 cm on 2 m, no split; high side: 4 m receive on 10 m, turned over, receive only */
    CHECK_EQ(parse("# mine\n\n23cm, A, B, 144200000, 1152000000, 0, 144200000, 144000000, 146000000, 1152000000, 0, 1, 0, 5\n"
                   "HIGH,A,B,28500000,99000000,1,28500000,28000000,29000000,99000000,1,1,0,0"), 2);
    CHECK(xvert_rx_air(&l[0], 144200000) == 1296200000ll && !xvert_split(&l[0]));
    CHECK(xvert_rx_air(&l[1], 28500000) == 70500000 && xvert_rx_air(&l[1], 28600000) == 70400000);
    CHECK(xvert_tx_for(&l[1], 28600000, &tx) && tx == 28600000);
    CHECK_EQ(xvert_may_tx(&l[1], 28500000, 0), XVERT_RX_ONLY);
    /* not linked: the transmitter stays */
    CHECK_EQ(parse("FIX,A,B,144200000,1152000000,0,144300000,144000000,146000000,1152000000,0,0,0,5"), 1);
    CHECK(xvert_tx_for(&l[0], 145000000, &tx) && tx == 144300000 && xvert_split(&l[0]));

    refused("X,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0", XVERT_COLUMNS);
    refused("X,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5,", XVERT_COLUMNS);
    refused("X,A,B,144200000,1152e6,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_COLUMNS);
    refused("X,A,B,144200000,,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_COLUMNS);
    refused("X,A,B,144200000,-1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_COLUMNS);
    refused("X,A,B,144200000,9999999999999,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_COLUMNS);
    refused("X,A,A,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_COLUMNS);
    refused("X,A,B,144200000,1152000000,2,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_COLUMNS);
    refused(",A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_BAD_NAME);
    refused("ABCDEFGHIJKLMNOP,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_BAD_NAME);
    refused("X,A,B,14200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_BAD_IF);
    refused("X,A,B,28500000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_BAD_PAIR);
    refused("X,A,B,144200000,1152000000,0,144200000,144000000,440000000,1152000000,0,1,0,5", XVERT_BAD_LIMITS);
    refused("X,A,B,144200000,1152000000,0,144200000,145000000,146000000,1152000000,0,1,0,5", XVERT_BAD_LIMITS);
    refused("X,A,B,144200000,1152000000,1,144200000,144000000,146000000,1152000000,0,1,0,5", XVERT_BAD_SIDE);
    refused("X,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,5000000,5", XVERT_BAD_AIR);
    refused("X,A,B,144200000,100000000,1,144200000,144000000,146000000,100000000,1,1,0,5", XVERT_BAD_AIR);
    refused("X,A,B,144200000,1152000000,0,144200000,144000000,146000000,1152000000,0,1,0,101", XVERT_BAD_POWER);
    {
        static char big[4000];
        uint32_t x = 7;

        memset(big, '1', 600);          /* a line without an end */
        CHECK_EQ(xvert_parse(big, 600, l, &bad, &why), 0);
        CHECK_EQ(why, XVERT_COLUMNS);
        for (int k = 0; k < 300; k++) { /* rubbish: nothing kept that is not whole */
            for (unsigned i = 0; i < sizeof big; i++)
                x = x * 1664525u + 1013904223u, big[i] = "0123456789,,,-\nAB #"[(x >> 24) % 19];
            for (int i = 0, n = xvert_parse(big, sizeof big, l, &bad, &why); i < n; i++)
                CHECK(xvert_tx_for(&l[i], l[i].if_rx, &tx) && l[i].max_pct <= 100);
        }
    }
    return check_done("test_xvert");
}
