/* the station page's live line (app/station_live.c) */
#include "host.h"
#include "lib.h"
#include "radio.h"
#include "station_live.h"

static uint32_t get32(const uint8_t *p)
{
    return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}

int main(void)
{
    struct station_now n = { .hz = 14205000, .centre = 14210000, .span_khz = 50, .sweeps = 0x12345, .mode = RADIO_USB,
                             .smeter = -12, .smeter_ok = 1, .battery = 96, .power = 1 };
    uint8_t bins[STATION_BINS], f[STATION_FRAME + 2];

    for (int i = 0; i < STATION_BINS; i++)
        bins[i] = (uint8_t)(i * 7);
    memset(f, 0xA5, sizeof f);
    station_frame(&n, bins, f);
    CHECK(!memcmp(f, "SBX\2", 4));
    CHECK_EQ(get32(f + 4), 14205000);
    CHECK_EQ(get32(f + 8), 14185000);
    CHECK_EQ(get32(f + 12), 14235000);
    CHECK_EQ(f[16] | f[17] << 8, 0x2345);
    CHECK_EQ(f[18], RADIO_USB);
    CHECK_EQ(f[19], 2 | 4);
    CHECK_EQ((int8_t)f[20], -12);
    CHECK_EQ(f[21], 96);
    CHECK_EQ(f[22] | f[23] << 8, STATION_BINS);
    CHECK(!memcmp(f + STATION_HEAD, bins, STATION_BINS));
    CHECK_EQ(f[STATION_FRAME], 0xA5);
    /* receiving: no Po, SWR, PA current or ALC, whatever is left from before */
    n.po_mw = 5000; n.swr_x10 = 13; n.id_ma = 1500; n.alc_pct = 40;
    n.vd_mv = 12760; n.batt_ma = -5; n.rf_pct = 50; n.max_pct = 10; n.temp = 1; n.tx_on = 1;
    station_frame(&n, bins, f);
    CHECK_EQ(f[24] | f[25] << 8, 0);
    CHECK_EQ(f[26], 0);
    CHECK_EQ(f[27], 1);
    CHECK_EQ(f[28] | f[29] << 8, 12760);
    CHECK_EQ(f[30] | f[31] << 8, 0);
    CHECK_EQ(f[32] | f[33] << 8, 0);
    CHECK_EQ(f[34], 50);
    CHECK_EQ(f[35], 10);
    CHECK_EQ(f[36], 0);
    CHECK_EQ(f[37], 1);
    n.tx = 1;
    station_frame(&n, bins, f);
    CHECK_EQ(f[24] | f[25] << 8, 5000);
    CHECK_EQ(f[26], 13);
    CHECK_EQ(f[30] | f[31] << 8, 1500);
    CHECK_EQ(f[36], 40);
    n.po_mw = 70000; n.swr_x10 = 999;
    station_frame(&n, bins, f);
    CHECK_EQ(f[24] | f[25] << 8, 65535);
    CHECK_EQ(f[26], 255);
    n.tx = 0;
    /* no centre: the frequency; no meter, no battery; the ends held */
    n.centre = 0; n.hz = 10000; n.smeter_ok = 0; n.battery = -1; n.tx = 1; n.charging = 1; n.power = 0;
    station_frame(&n, bins, f);
    CHECK_EQ(get32(f + 8), 0);
    CHECK_EQ(get32(f + 12), 35000);
    CHECK_EQ(f[19], 1 | 8);
    CHECK_EQ(f[20], 0);
    CHECK_EQ(f[21], 255);
    n.smeter_ok = 1; n.smeter = 900;
    station_frame(&n, bins, f);
    CHECK_EQ((int8_t)f[20], 127);
    /* no scope: no bins of before */
    n.span_khz = 0;
    station_frame(&n, bins, f);
    for (int i = 0; i < STATION_BINS; i++)
        CHECK_EQ(f[STATION_HEAD + i], 0);
    CHECK_EQ(station_mode("USB"), RADIO_USB);
    CHECK_EQ(station_mode("LSB"), RADIO_LSB);
    CHECK_EQ(station_mode("CW"), RADIO_CW);
    CHECK_EQ(station_mode("usb"), -1);
    CHECK_EQ(station_mode("DMR"), -1);
    CHECK_EQ(station_mode(""), -1);
    CHECK(station_span_ok(5) && station_span_ok(1000) && !station_span_ok(0) && !station_span_ok(-50) && !station_span_ok(51));
    return check_done("station_live");
}
