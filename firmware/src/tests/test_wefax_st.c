/* WEFAX's stations (apps/wefax/wefax_st.c): every one found again from its
 * dial, in order, in the HF range; the dial 1.9 kHz under the assigned
 * frequency, as two US stations' own pages print it. */
#include <string.h>
#include "host.h"
#include "wefax_st.h"

int main(void)
{
    int s, f;

    CHECK_EQ(wefax_dial(12412500), 12410600u);  /* Kodiak: "12412.5", tuned at 12410.6 */
    CHECK_EQ(wefax_dial(4235000), 4233100u);
    for (int i = 0; i < WEFAX_STATIONS; i++) {
        int n = wefax_freqs(i);

        CHECK(n >= 2);
        CHECK(strlen(wefax_stations[i].name) >= 8 && strlen(wefax_stations[i].name) <= 17);
        for (int k = 0; k < n; k++) {
            uint32_t hz = wefax_stations[i].hz[k];

            CHECK(hz > 2000000 && hz < 25000000);
            CHECK(!k || hz > wefax_stations[i].hz[k - 1]);
            CHECK_EQ(wefax_find(wefax_dial(hz) + 100, &s, &f), 0);
            CHECK_EQ(wefax_stations[s].hz[f], hz);
        }
    }
    CHECK_EQ(wefax_freqs(-1), 0);
    CHECK_EQ(wefax_freqs(WEFAX_STATIONS), 0);
    CHECK_EQ(wefax_find(14074000, &s, &f), -1);
    return check_done("test_wefax_st");
}
