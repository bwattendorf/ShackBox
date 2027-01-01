/* The weather fax stations: see wefax_st.h. Athens is printed by its
 * carrier there ("center frequency is 1.9 kHz higher"): added here. Left
 * out: Bangkok (carrier or assigned, the booklet does not know), Murmansk
 * ("may no longer be transmitted"), Wellington and the Canadian Arctic
 * (ended), Beijing and Shanghai (no current schedule). */
#include "wefax_st.h"

const struct wefax_station wefax_stations[WEFAX_STATIONS] = {
    { "Boston NMF", { 4235000, 6340500, 9110000, 12750000 } },
    { "New Orleans NMG", { 4317900, 8503900, 12789900, 17146400 } },
    { "Point Reyes NMC", { 4346000, 8682000, 12786000, 17151200, 22527000 } },
    { "Kodiak NOJ", { 2054000, 4298000, 8459000, 12412500 } },
    { "Honolulu KVM70", { 9982500, 11090000, 16135000 } },
    { "Sydney NS VCO", { 4416000, 6915100 } },
    { "Northwood GYA", { 2618500, 4610000, 8040000, 11086500 } },
    { "Hamburg DDH", { 3855000, 7880000, 13882500 } },
    { "Athens SVJ4", { 4482900, 8106900 } },
    { "Tokyo JMH", { 3622500, 7795000, 13988500 } },
    { "Seoul HLL2", { 3585000, 5857500, 7433500, 9165000, 13570000 } },
    { "Guangzhou XSQ", { 4199750, 8412500, 12629250, 16826250 } },
    { "Charleville VMC", { 2628000, 5100000, 11030000, 13920000, 20469000 } },
    { "Wiluna VMW", { 5755000, 7535000, 10555000, 15615000, 18060000 } },
    { "Valparaiso CBV", { 4228000, 8677000, 17146400 } },
    { "Punta Arenas CBM", { 4322000, 8696000 } },
};

uint32_t wefax_dial(uint32_t assigned_hz)
{
    return assigned_hz - WEFAX_BELOW;
}

int wefax_freqs(int station)
{
    int n = 0;

    if (station < 0 || station >= WEFAX_STATIONS)
        return 0;
    while (n < WEFAX_FREQS && wefax_stations[station].hz[n])
        n++;
    return n;
}

int wefax_find(uint32_t dial_hz, int *station, int *freq)
{
    for (int s = 0; s < WEFAX_STATIONS; s++)
        for (int f = 0; f < wefax_freqs(s); f++) {
            uint32_t d = wefax_dial(wefax_stations[s].hz[f]);

            if (dial_hz + 300 > d && dial_hz < d + 300) {
                *station = s;
                *freq = f;
                return 0;
            }
        }
    return -1;
}
