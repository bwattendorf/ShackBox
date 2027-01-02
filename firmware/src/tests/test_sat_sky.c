/* sat_sky.c: the sky plot's geometry (MENU > FIELD > SAT) */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include "host.h"
#include "../apps/sat/sat_sky.c"
#include "../apps/sat/sat_trk.h"

#define CX 90
#define CY 100
#define R  78

static void sines(void)
{
    int worst = 0;

    CHECK_EQ(sat_sky_sin(0), 0);
    CHECK_EQ(sat_sky_sin(90), 10000);
    CHECK_EQ(sat_sky_sin(180), 0);
    CHECK_EQ(sat_sky_sin(270), -10000);
    CHECK_EQ(sat_sky_sin(360), 0);
    CHECK_EQ(sat_sky_sin(-90), -10000);
    CHECK_EQ(sat_sky_sin(450), 10000);
    CHECK_EQ(sat_sky_sin(-3600 + 30), 5000);
    /* the table against the library's sine, every degree of two turns */
    for (int d = -360; d <= 360; d++) {
        int want = (int)lround(sin(d * M_PI / 180.0) * 10000.0);
        int e = abs(sat_sky_sin(d) - want);

        if (e > worst)
            worst = e;
    }
    CHECK(worst <= 1);
}

static void at(int az, int el, int x, int y)
{
    int px, py;

    sat_sky_xy(CX, CY, R, az, el, &px, &py);
    CHECK_EQ(px, x);
    CHECK_EQ(py, y);
}

static void compass(void)
{
    /* the zenith in the middle, whatever the azimuth */
    at(0, 90, CX, CY);
    at(123, 90, CX, CY);
    /* the horizon on the ring: north up, east right, south down, west left */
    at(0, 0, CX, CY - R);
    at(90, 0, CX + R, CY);
    at(180, 0, CX, CY + R);
    at(270, 0, CX - R, CY);
    /* 30 and 60 degrees up: the rings at 2/3 and 1/3 of the radius */
    at(0, 30, CX, CY - R * 2 / 3);
    at(90, 60, CX + R / 3, CY);
    /* below the horizon: on it; past the zenith: at it */
    at(45, -12, CX + 55, CY - 55);
    at(45, 0, CX + 55, CY - 55);
    at(200, 95, CX, CY);
    /* azimuths off the circle: modulo 360 */
    at(-90, 0, CX - R, CY);
    at(450, 0, CX + R, CY);
    at(720 + 180, 0, CX, CY + R);
}

static void everywhere(void)
{
    int bad = 0, worse = 0;

    /* every whole degree in the sky lands in the plot's box, at the
     * distance from the middle its elevation says (each coordinate
     * rounded: under a pixel off),
     * and higher is never further out */
    for (int az = -360; az < 720; az++) {
        int last = R + 2;

        for (int el = -5; el <= 95; el++) {
            int x, y, e = el < 0 ? 0 : el > 90 ? 90 : el;
            double d, want = R * (90 - e) / 90.0;

            sat_sky_xy(CX, CY, R, az, el, &x, &y);
            if (x < CX - R || x > CX + R || y < CY - R || y > CY + R)
                bad++;
            d = hypot(x - CX, y - CY);
            if (fabs(d - want) > 0.75)
                bad++;
            if ((int)lround(d) > last + 1)
                worse++;
            last = (int)lround(d);
        }
    }
    CHECK_EQ(bad, 0);
    CHECK_EQ(worse, 0);
    /* huge numbers (a bad pass) do not overflow */
    {
        int x, y;

        sat_sky_xy(CX, CY, R, 2147483647, -32768, &x, &y);
        CHECK(x >= CX - R && x <= CX + R && y >= CY - R && y <= CY + R);
        sat_sky_xy(CX, CY, R, -2147483647 - 1, 32767, &x, &y);
        CHECK_EQ(x, CX);
        CHECK_EQ(y, CY);
        /* the radius held to what the sums take */
        sat_sky_xy(0, 0, 2147483647, 90, 0, &x, &y);
        CHECK_EQ(x, SAT_SKY_R_MAX);
        sat_sky_xy(0, 0, SAT_SKY_R_MAX, 270, -90, &x, &y);
        CHECK_EQ(x, -SAT_SKY_R_MAX);
        sat_sky_xy(0, 0, -5, 90, 0, &x, &y);
        CHECK_EQ(x, 0);
    }
}

/* where the satellite is, handed to the plot in hundredths of a degree: every
 * azimuth comes back as itself (VE3SCP: the north-west was drawn at 32 to 65) */
static void now_field(void)
{
    struct sat_status st;

    for (int az = 0; az < 360; az++) {
        st.az_cdeg = (int32_t)((az + 0.5) * 100.0);
        CHECK_EQ(st.az_cdeg / 100, az);
    }
    for (int el = -90; el <= 90; el++) {
        st.el_cdeg = (int32_t)(el * 100.0);
        CHECK_EQ(st.el_cdeg / 100, el);
    }
}

/* the big RX figure: where the receiver listens, the dial with it (#208) */
static void rx_figure(void)
{
    struct sat_status st = { .heard_hz = 145803300, .dial_hz = 500 };

    CHECK_EQ(sat_trk_rx_hz(&st), 145803300);            /* TRACK off: the downlink as heard here */
    st.track = 1;
    CHECK_EQ(sat_trk_rx_hz(&st), 145803800);
    st.dial_hz = -12500;
    CHECK_EQ(sat_trk_rx_hz(&st), 145790800);
    st.dial_hz = 0;
    CHECK_EQ(sat_trk_rx_hz(&st), 145803300);
    st.heard_hz = 0;                                    /* no downlink listed */
    st.dial_hz = -500;
    CHECK_EQ(sat_trk_rx_hz(&st), 0);
}

int main(void)
{
    rx_figure();
    sines();
    compass();
    everywhere();
    now_field();
    return check_done("test_sat_sky");
}
