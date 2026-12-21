# Reference range rates and Doppler frequencies through whole passes, from
# Skyfield 1.55 + python-sgp4 2.27 (both MIT), used as a black box.
# Run: python3 -I gen_uplink_skyfield.py > uplink_skyfield.csv
#
# Element sets: 18 SDS (Space-Track.org) sets for the ISS, SO-50 and RS-44
# as served by the SatNOGS DB TLE API on 2026-12-20 (docs/PROVENANCE.md).
# Observer: Boston (a made-up test position, not anyone's station).
from datetime import datetime, timezone
from skyfield.api import EarthSatellite, load, wgs84

C = 299792.458
SATS = [
    ("iss", "1 25544U 98067A   26354.54458139  .00003552  00000-0  70354-4 0  9997",
            "2 25544  51.6320  97.7367 0006902 149.1063 211.0333 15.49931960600645"),
    ("so50", "1 27607U 02058C   26354.51621341  .00000247  00000-0  47366-4 0  9993",
             "2 27607  64.5526 272.3372 0064804 227.7553 131.8046 14.83408644292098"),
    ("rs44", "1 44909U 19096E   26354.38644111  .00000034  00000-0  82760-4 0  9993",
             "2 44909  82.5203 215.9713 0218425  69.0991 293.3342 12.79750877326169"),
]
LAT, LON, H = 42.36, -71.06, 20.0
ts = load.timescale()
o = wgs84.latlon(LAT, LON, elevation_m=H)
print("# sat, pass, unix_ms, el_deg, range_rate_km_s  (pass rows: #PASS sat n aos_ms tca_ms los_ms max_el)")
for name, l1, l2 in SATS:
    s = EarthSatellite(l1, l2, name, ts)
    t0 = ts.utc(2026, 12, 21)
    t1 = ts.utc(2026, 12, 23)
    times, events = s.find_events(o, t0, t1, altitude_degrees=0.0)
    passes = []
    cur = {}
    for t, e in zip(times, events):
        if e == 0:
            cur = {"aos": t}
        elif e == 1 and "aos" in cur:
            cur["tca"] = t
        elif e == 2 and "tca" in cur:
            cur["los"] = t
            passes.append(cur)
            cur = {}
    # Keep the first two passes above 20 degrees.
    kept = 0
    for p in passes:
        el = (s - o).at(p["tca"]).altaz()[0].degrees
        if el < 20.0 or kept == 2:
            continue
        ms = lambda t: int(round(t.utc_datetime().timestamp() * 1000.0))
        a, b, c = ms(p["aos"]), ms(p["tca"]), ms(p["los"])
        print(f"#PASS {name} {kept} {a} {b} {c} {el:.4f}")
        k = a
        while k <= c:
            t = ts.from_datetime(datetime.fromtimestamp(k / 1000.0, tz=timezone.utc))
            alt, az, dist, _, _, rr = (s - o).at(t).frame_latlon_and_rates(o)
            print(f"{name},{kept},{k},{alt.degrees:.6f},{rr.km_per_s:.9f}")
            k += 10000
        kept += 1
for name, l1, l2 in SATS:
    print("#TLE", name, l1)
    print("#TLE", name, l2)
