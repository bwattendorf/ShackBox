/* splash.h: how long the gui task keeps the screen dark for the start
 * screen (Fix 2026-12-18: the main screen, then the splash, then the main
 * screen again) */
#include "host.h"
#include "../app/splash.h"

static void hold(void)
{
    /* splash_load not finished: dark, up to the limit */
    CHECK(splash_hold(0, 0));
    CHECK(splash_hold(0, 1000));
    CHECK(splash_hold(0, SPLASH_WAIT_MS - 1));
    /* the limit: a slow or missing card never holds the start */
    CHECK(!splash_hold(0, SPLASH_WAIT_MS));
    CHECK(!splash_hold(0, 0xFFFFFFFFu));
    /* finished (read, no file, OFF, not read): lit at once */
    CHECK(!splash_hold(1, 0));
    CHECK(!splash_hold(1, SPLASH_WAIT_MS - 1));
    /* the limit is 3 s, and longer than the picture is shown would be wrong */
    CHECK_EQ(SPLASH_WAIT_MS, 3000);
    CHECK(SPLASH_WAIT_MS > 0 && SPLASH_WAIT_MS <= 3000);
}

int main(void)
{
    hold();
    return check_done("test_splash");
}
