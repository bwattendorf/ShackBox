/* Look angles, passes and Doppler: see sat_look.h */
#include "sat_look.h"
#include "sat_math.h"

#define WGS84_A 6378.137
#define WGS84_F (1.0 / 298.257223563)
#define OMEGA_E 7.292115146706979e-5    /* rad/s */

void sat_obs_set(struct sat_obs *o, int32_t lat_e6, int32_t lon_e6, int32_t height_m)
{
    double lat = (double)lat_e6 * 1e-6 * SM_PI / 180.0, lon = (double)lon_e6 * 1e-6 * SM_PI / 180.0;
    double e2 = WGS84_F * (2.0 - WGS84_F), n, h = (double)height_m / 1000.0;

    o->sin_lat = sm_sin(lat);
    o->cos_lat = sm_cos(lat);
    o->sin_lon = sm_sin(lon);
    o->cos_lon = sm_cos(lon);
    n = WGS84_A / sm_sqrt(1.0 - e2 * o->sin_lat * o->sin_lat);
    o->ecef[0] = (n + h) * o->cos_lat * o->cos_lon;
    o->ecef[1] = (n + h) * o->cos_lat * o->sin_lon;
    o->ecef[2] = (n * (1.0 - e2) + h) * o->sin_lat;
}

/* the view, and the Earth-fixed speed (km/s) for the pass search's step */
static int view(const struct sat_orbit *s, const struct sat_obs *o, int64_t ms, struct sat_view *out,
                double *speed)
{
    double r[3], v[3], g, sg, cg, re[3], ve[3], rho[3], south, east, up;
    int e = sat_orbit_at(s, ms, r, v);

    if (e)
        return e;
    g = sat_gmst_ms(ms);
    sg = sm_sin(g);
    cg = sm_cos(g);
    re[0] = cg * r[0] + sg * r[1];
    re[1] = -sg * r[0] + cg * r[1];
    re[2] = r[2];
    ve[0] = cg * v[0] + sg * v[1] + OMEGA_E * re[1];
    ve[1] = -sg * v[0] + cg * v[1] - OMEGA_E * re[0];
    ve[2] = v[2];
    for (int i = 0; i < 3; i++)
        rho[i] = re[i] - o->ecef[i];
    south = o->sin_lat * o->cos_lon * rho[0] + o->sin_lat * o->sin_lon * rho[1] - o->cos_lat * rho[2];
    east = -o->sin_lon * rho[0] + o->cos_lon * rho[1];
    up = o->cos_lat * o->cos_lon * rho[0] + o->cos_lat * o->sin_lon * rho[1] + o->sin_lat * rho[2];
    out->range_km = sm_sqrt(rho[0] * rho[0] + rho[1] * rho[1] + rho[2] * rho[2]);
    out->az_deg = sm_atan2(east, -south) * 180.0 / SM_PI;
    if (out->az_deg < 0.0)
        out->az_deg += 360.0;
    out->el_deg = sm_asin(up / out->range_km) * 180.0 / SM_PI;
    out->rate_km_s = (rho[0] * ve[0] + rho[1] * ve[1] + rho[2] * ve[2]) / out->range_km;
    if (speed)
        *speed = sm_sqrt(ve[0] * ve[0] + ve[1] * ve[1] + ve[2] * ve[2]);
    return 0;
}

int sat_view_at(const struct sat_orbit *s, const struct sat_obs *o, int64_t unix_ms, struct sat_view *out)
{
    return view(s, o, unix_ms, out, 0);
}

int64_t sat_doppler_hz(int64_t f_hz, double rate_km_s)
{
    return (int64_t)sm_round((double)f_hz * (1.0 - rate_km_s / SAT_C_KM_S));
}

int64_t sat_uplink_hz(int64_t f_hz, double rate_km_s)
{
    return (int64_t)sm_round((double)f_hz / (1.0 - rate_km_s / SAT_C_KM_S));
}

/* ------------------------------------------------------------- passes */

#define MIN_STEP_MS 5000
#define MAX_STEP_MS 600000
#define EDGE_MS     250

struct probe {
    const struct sat_orbit *s;
    const struct sat_obs *o;
    double min_el;
    int err;                            /* the first SAT_E_* met */
};

/* elevation above the limit at @ms; *@step the safe step from there,
 * *@az the azimuth */
static double probe(struct probe *p, int64_t ms, int64_t *step, double *az)
{
    struct sat_view w;
    double speed, d, st;
    int e = view(p->s, p->o, ms, &w, &speed);

    if (e) {
        if (!p->err)
            p->err = e;
        return -90.0;
    }
    d = w.el_deg - p->min_el;
    if (step) {
        st = 0.8 * sm_fabs(d) * SM_PI / 180.0 * w.range_km / (speed + 0.5) * 1000.0;
        *step = st < MIN_STEP_MS ? MIN_STEP_MS : st > MAX_STEP_MS ? MAX_STEP_MS : (int64_t)st;
    }
    if (az)
        *az = w.az_deg;
    return d;
}

static int64_t edge(struct probe *p, int64_t lo, int64_t hi, int rising)
{
    while (hi - lo > EDGE_MS && !p->err) {
        int64_t mid = lo + (hi - lo) / 2;

        if ((probe(p, mid, 0, 0) >= 0.0) == rising)
            hi = mid;
        else
            lo = mid;
    }
    return rising ? hi : lo;
}

int sat_next_pass(const struct sat_orbit *s, const struct sat_obs *o, int64_t from_ms, int64_t until_ms,
                  double min_el_deg, struct sat_pass *out)
{
    struct probe p = { s, o, min_el_deg, 0 };
    int64_t step, t, aos = 0, los = 0, best, limit = until_ms > from_ms ? until_ms : from_ms, span;
    int found = 0, n = 24;
    double best_e = -1e9, a, b, c, d, fc, fd, te, g = 0.6180339887498949;

    *out = (struct sat_pass){ 0 };
    if (probe(&p, from_ms, &step, 0) >= 0.0) {
        int64_t back = (int64_t)(sat_tle_period_min(&s->tle) * 60000.0);

        out->in_progress = 1;
        for (t = from_ms; from_ms - t < back && !p.err;) {
            int64_t prev = t;

            probe(&p, t, &step, 0);
            t -= step;
            if (probe(&p, t, 0, 0) < 0.0) {
                aos = edge(&p, t, prev, 1);
                found = 1;
                break;
            }
        }
        if (!found)
            aos = from_ms - back;
    } else {
        for (t = from_ms; t < limit && !p.err;) {
            double e = probe(&p, t, &step, 0);
            int64_t next = t + step < limit ? t + step : limit;

            if (e < 0.0 && probe(&p, next, 0, 0) >= 0.0) {
                aos = edge(&p, t, next, 1);
                found = 1;
                break;
            }
            if (next == t)
                break;
            t = next;
        }
        if (p.err)
            return -p.err;
        if (!found)
            return 0;
    }
    /* the set */
    out->open_end = 1;
    for (t = aos > from_ms ? aos : from_ms; t < limit && !p.err;) {
        int64_t next;

        probe(&p, t, &step, 0);
        next = t + step < limit ? t + step : limit;
        if (probe(&p, next, 0, 0) < 0.0) {
            los = edge(&p, t, next, 0);
            out->open_end = 0;
            break;
        }
        if (next == t)
            break;
        t = next;
    }
    if (out->open_end)
        los = limit;
    /* the top: samples, then golden-section search about the best */
    span = los - aos;
    best = aos;
    for (int i = 0; i <= n; i++) {
        int64_t ti = aos + span * i / n;
        double e = probe(&p, ti, 0, 0);

        if (e > best_e) {
            best_e = e;
            best = ti;
        }
    }
    a = (double)(best - span / n > aos ? best - span / n : aos);
    b = (double)(best + span / n < los ? best + span / n : los);
    c = b - g * (b - a);
    d = a + g * (b - a);
    fc = probe(&p, (int64_t)c, 0, 0);
    fd = probe(&p, (int64_t)d, 0, 0);
    while (b - a > 200.0) {
        if (fc > fd) {
            b = d;
            d = c;
            fd = fc;
            c = b - g * (b - a);
            fc = probe(&p, (int64_t)c, 0, 0);
        } else {
            a = c;
            c = d;
            fc = fd;
            d = a + g * (b - a);
            fd = probe(&p, (int64_t)d, 0, 0);
        }
    }
    out->tca_ms = (int64_t)((a + b) / 2.0);
    te = probe(&p, out->tca_ms, 0, &out->tca_az_deg);
    if (te < best_e) {
        out->tca_ms = best;
        te = probe(&p, best, 0, &out->tca_az_deg);
    }
    if (p.err)
        return -p.err;
    out->aos_ms = aos;
    out->los_ms = los;
    out->max_el_deg = te + min_el_deg;
    probe(&p, aos, 0, &out->aos_az_deg);
    probe(&p, los, 0, &out->los_az_deg);
    return 1;
}
