/* The simulator's stand-in for the NCDXF/IARU beacon schedule library
 * (shackbox_ncdxf.h). The ARM firmware links the Rust crate (crates/ncdxf)
 * through the FFI; the PC simulator does not link it, so these fakes give
 * the BEACONS page (apps/beacons) the same schedule and geometry to draw.
 * The station table and band frequencies are the published NCDXF/IARU
 * facts (the same the crate holds; docs/PROVENANCE.md). Receive only. */
#include <math.h>
#include <string.h>
#include "maiden.h"
#include "shackbox_ncdxf.h"

#define N_BEACONS 18
#define N_BANDS 5
#define SLOT_SECS 10u
#define CYCLE_SECS (N_BEACONS * SLOT_SECS)

static const char *const band_label[N_BANDS] = { "20m", "17m", "15m", "12m", "10m" };
static const uint32_t band_khz[N_BANDS] = { 14100, 18110, 21150, 24930, 28200 };

struct st {
    const char *call;
    const char *qth;
    int32_t lat_e6, lon_e6;
};
static const struct st beacons[N_BEACONS] = {
    { "4U1UN", "United Nations, New York", 40750000, -73966667 },
    { "VE8AT", "Eureka, Nunavut", 79983333, -85950000 },
    { "W6WX", "Mt. Umunhum, California", 37150000, -121900000 },
    { "KH6RS", "Laie, Hawaii", 21633333, -157916667 },
    { "ZL6B", "Masterton, New Zealand", -41050000, 175600000 },
    { "VK6RBP", "Rolystone, Australia", -32100000, 116050000 },
    { "JA2IGY", "Mt. Asama, Japan", 34450000, 136783333 },
    { "RR9O", "Novosibirsk, Russia", 54983333, 82900000 },
    { "VR2B", "Hong Kong", 22266667, 114183333 },
    { "4S7B", "Colombo, Sri Lanka", 6900000, 79866667 },
    { "ZS6DN", "Pretoria, South Africa", -25900000, 28266667 },
    { "5Z4B", "Kilifi, Kenya", -3616667, 39833333 },
    { "4X6TU", "Tel Aviv, Israel", 32100000, 34800000 },
    { "OH2B", "Espoo, Finland", 60183333, 24833333 },
    { "CS3B", "Santo da Serra, Madeira", 32716667, -16800000 },
    { "LU4AA", "Buenos Aires, Argentina", -34616667, -58350000 },
    { "OA4B", "Lima, Peru", -12066667, -76950000 },
    { "YV5B", "Caracas, Venezuela", 10416667, -66850000 },
};

int sbx_ncdxf_beacon_count(void) { return N_BEACONS; }
int sbx_ncdxf_band_count(void) { return N_BANDS; }

const char *sbx_ncdxf_band_name(int i)
{
    return (i >= 0 && i < N_BANDS) ? band_label[i] : "";
}
uint32_t sbx_ncdxf_band_khz(int i)
{
    return (i >= 0 && i < N_BANDS) ? band_khz[i] : 0;
}
const char *sbx_ncdxf_call(int i)
{
    return (i >= 0 && i < N_BEACONS) ? beacons[i].call : "";
}
const char *sbx_ncdxf_qth(int i)
{
    return (i >= 0 && i < N_BEACONS) ? beacons[i].qth : "";
}
int32_t sbx_ncdxf_lat_e6(int i)
{
    return (i >= 0 && i < N_BEACONS) ? beacons[i].lat_e6 : 0;
}
int32_t sbx_ncdxf_lon_e6(int i)
{
    return (i >= 0 && i < N_BEACONS) ? beacons[i].lon_e6 : 0;
}

int sbx_ncdxf_slot(uint32_t utc) { return (int)((utc % CYCLE_SECS) / SLOT_SECS); }
int sbx_ncdxf_secs_into_slot(uint32_t utc) { return (int)(utc % SLOT_SECS); }

int sbx_ncdxf_on_band(uint32_t utc, int band)
{
    int slot;

    if (band < 0 || band >= N_BANDS)
        return SBX_NCDXF_BAD_ARG;
    slot = sbx_ncdxf_slot(utc);
    return (slot - band + N_BEACONS) % N_BEACONS;
}

int sbx_ncdxf_on_now(uint32_t utc, uint32_t *out, int cap)
{
    if (!out || cap < N_BANDS)
        return SBX_NCDXF_BAD_ARG;
    for (int b = 0; b < N_BANDS; b++)
        out[b] = (uint32_t)sbx_ncdxf_on_band(utc, b);
    return N_BANDS;
}

static void rb(int32_t lat1_e6, int32_t lon1_e6, int beacon, uint32_t *dist_km, uint32_t *brg)
{
    double la1 = lat1_e6 / 1e6 * M_PI / 180.0, lo1 = lon1_e6 / 1e6 * M_PI / 180.0;
    double la2 = beacons[beacon].lat_e6 / 1e6 * M_PI / 180.0;
    double lo2 = beacons[beacon].lon_e6 / 1e6 * M_PI / 180.0;
    double dlo = lo2 - lo1, dla = la2 - la1;
    double a = sin(dla / 2) * sin(dla / 2) + cos(la1) * cos(la2) * sin(dlo / 2) * sin(dlo / 2);
    double c = 2 * atan2(sqrt(a), sqrt(1 - a));
    double y = sin(dlo) * cos(la2);
    double x = cos(la1) * sin(la2) - sin(la1) * cos(la2) * cos(dlo);
    double b = atan2(y, x) * 180.0 / M_PI;

    *dist_km = (uint32_t)(6371.0 * c + 0.5);
    *brg = (uint32_t)(fmod(b + 360.0, 360.0));
}

int sbx_ncdxf_range_bearing_e6(int32_t lat_e6, int32_t lon_e6, int beacon,
                               uint32_t *dist_km, uint32_t *bearing_deg)
{
    if (beacon < 0 || beacon >= N_BEACONS || !dist_km || !bearing_deg)
        return SBX_NCDXF_BAD_ARG;
    rb(lat_e6, lon_e6, beacon, dist_km, bearing_deg);
    return 0;
}

int sbx_ncdxf_range_bearing_grid(const char *grid, int beacon,
                                 uint32_t *dist_km, uint32_t *bearing_deg)
{
    int32_t lat = 0, lon = 0;

    if (beacon < 0 || beacon >= N_BEACONS || !dist_km || !bearing_deg)
        return SBX_NCDXF_BAD_ARG;
    if (!grid || maiden_pos(grid, &lat, &lon))
        return SBX_NCDXF_BAD_GRID;
    rb(lat, lon, beacon, dist_km, bearing_deg);
    return 0;
}

int sbx_ncdxf_heard(uint32_t utc, int32_t lat_e6, int32_t lon_e6,
                    const int32_t *levels, int n_levels,
                    struct sbx_ncdxf_heard *out, int cap)
{
    if (!levels || n_levels < N_BANDS || !out || cap < N_BANDS)
        return SBX_NCDXF_BAD_ARG;
    for (int b = 0; b < N_BANDS; b++) {
        int bc = sbx_ncdxf_on_band(utc, b);

        out[b].band = (uint32_t)b;
        out[b].beacon = (uint32_t)bc;
        out[b].level = levels[b];
        rb(lat_e6, lon_e6, bc, &out[b].dist_km, &out[b].bearing_deg);
    }
    return N_BANDS;
}
