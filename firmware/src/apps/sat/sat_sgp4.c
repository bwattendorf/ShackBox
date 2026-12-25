/* Element sets and SGP4/SDP4: see sat_sgp4.h */
#include "sat_math.h"
#include "sat_sgp4.h"

/* WGS-72, as the element sets are made with */
#define MU    398600.8
#define RE    6378.135
#define J2    0.001082616
#define J3    -0.00000253881
#define J4    -0.00000165597
#define J3OJ2 (J3 / J2)
#define X2O3  (2.0 / 3.0)
#define DEG   (SM_PI / 180.0)
#define JD_UNIX 2440587.5
#define RPTIM 4.37526908801129966e-3    /* the Earth's turn, rad/min */

/* ------------------------------------------------------------- dates */

int64_t sat_days_from_civil(int y, int m, int d)
{
    int64_t yy = m <= 2 ? y - 1 : y;
    int64_t era = (yy >= 0 ? yy : yy - 399) / 400;
    int64_t yoe = yy - era * 400;
    int64_t mp = (m + 9) % 12;
    int64_t doy = (153 * mp + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;

    return era * 146097 + doe - 719468;
}

static double gmst_t(double t)
{
    double sec = ((-6.2e-6 * t + 0.093104) * t + (876600.0 * 3600.0 + 8640184.812866)) * t + 67310.54841;
    double g = sm_fmod(sec * (SM_TWO_PI / 86400.0), SM_TWO_PI);

    return g < 0.0 ? g + SM_TWO_PI : g;
}

double sat_gmst_jd(double jd)
{
    return gmst_t((jd - 2451545.0) / 36525.0);
}

double sat_gmst_ms(int64_t unix_ms)
{
    return gmst_t((double)(unix_ms - 946728000000LL) / 86400000.0 / 36525.0);
}

/* ------------------------------------------------------------- TLEs */

int sat_tle_checksum(const char *line, int n)
{
    int s = 0;

    for (int i = 0; i < n && i < 68; i++) {
        if (line[i] >= '0' && line[i] <= '9')
            s += line[i] - '0';
        else if (line[i] == '-')
            s += 1;
    }
    return s % 10;
}

static double pow10i(int k)
{
    double p = 1.0;

    while (k-- > 0)
        p *= 10.0;
    return p;
}

/* columns @a..@b (0-based, b excluded) without the spaces at either end */
static void span(const char *l, int a, int b, int *s, int *e)
{
    while (a < b && l[a] == ' ')
        a++;
    while (b > a && l[b - 1] == ' ')
        b--;
    *s = a;
    *e = b;
}

/* "[-+]ddd[.ddd]"; blank: 0 if @blank_zero */
static int decimal(const char *l, int a, int b, int blank_zero, double *out)
{
    int s, e, neg = 0, point = 0, frac = 0, digits = 0;
    uint64_t m = 0;

    span(l, a, b, &s, &e);
    if (s == e) {
        *out = 0.0;
        return blank_zero ? 0 : SAT_TLE_FIELD;
    }
    if (l[s] == '-' || l[s] == '+')
        neg = l[s++] == '-';
    for (; s < e; s++) {
        char c = l[s];

        if (c >= '0' && c <= '9') {
            if (digits >= 18)
                return SAT_TLE_FIELD;
            m = m * 10 + (uint64_t)(c - '0');
            digits++;
            frac += point;
        } else if (c == '.' && !point) {
            point = 1;
        } else {
            return SAT_TLE_FIELD;
        }
    }
    if (!digits)
        return SAT_TLE_FIELD;
    *out = (double)m / pow10i(frac);
    if (neg)
        *out = -*out;
    return 0;
}

/* " 12345-3" = 0.12345e-3; blank: 0 */
static int implied(const char *l, int a, int b, double *out)
{
    int s, e, neg = 0, ex, n = 0;
    uint64_t m = 0;
    double v;

    span(l, a, b, &s, &e);
    *out = 0.0;
    if (s == e)
        return 0;
    if (l[s] == '-' || l[s] == '+')
        neg = l[s++] == '-';
    if (e - s < 3 || l[e - 1] < '0' || l[e - 1] > '9')
        return SAT_TLE_FIELD;
    ex = l[e - 1] - '0';
    if (l[e - 2] == '-')
        ex = -ex;
    else if (l[e - 2] != '+' && l[e - 2] != ' ')
        return SAT_TLE_FIELD;
    for (int i = s; i < e - 2; i++) {
        if (l[i] < '0' || l[i] > '9')
            return SAT_TLE_FIELD;
        m = m * 10 + (uint64_t)(l[i] - '0');
        n++;
    }
    v = (double)m / pow10i(n);
    v = ex >= 0 ? v * pow10i(ex) : v / pow10i(-ex);
    *out = neg ? -v : v;
    return 0;
}

/* columns 3-7: digits, or Alpha-5 (A = 10 .. Z = 33 without I and O) */
static int catalog(const char *l, uint32_t *out)
{
    int s, e;
    uint32_t high = 0, n = 0;

    span(l, 2, 7, &s, &e);
    if (s == e)
        return SAT_TLE_FIELD;
    if (l[s] >= 'A' && l[s] <= 'Z') {
        char c = l[s++];

        if (c == 'I' || c == 'O')
            return SAT_TLE_FIELD;
        high = (uint32_t)(c - 'A') + 10 - (c > 'I') - (c > 'O');
        high *= 10000;
    }
    for (; s < e; s++) {
        if (l[s] < '0' || l[s] > '9')
            return SAT_TLE_FIELD;
        n = n * 10 + (uint32_t)(l[s] - '0');
    }
    *out = high + n;
    return 0;
}

static int strip(const char *l, int n)
{
    while (n > 0 && (l[n - 1] == '\n' || l[n - 1] == '\r'))
        n--;
    return n;
}

int sat_tle_parse(const char *l1, int n1, const char *l2, int n2, int check_sum, struct sat_tle *t)
{
    uint32_t c2;
    double yy;
    int r, s, e;
    uint64_t em = 0;

    n1 = strip(l1, n1);
    n2 = strip(l2, n2);
    if (n1 < 69 || n2 < 69 || l1[0] != '1' || l1[1] != ' ' || l2[0] != '2' || l2[1] != ' ')
        return SAT_TLE_FORMAT;
    if (check_sum && (l1[68] - '0' != sat_tle_checksum(l1, n1) || l2[68] - '0' != sat_tle_checksum(l2, n2)))
        return SAT_TLE_CHECKSUM;
    if ((r = catalog(l1, &t->catalog)) || (r = catalog(l2, &c2)))
        return r;
    if (c2 != t->catalog)
        return SAT_TLE_MISMATCH;
    if ((r = decimal(l1, 18, 20, 0, &yy)) || yy < 0 || yy >= 100)
        return SAT_TLE_FIELD;
    t->epoch_year = (int)yy < 57 ? 2000 + (int)yy : 1900 + (int)yy;
    if ((r = decimal(l1, 20, 32, 0, &t->epoch_day)) || t->epoch_day < 1.0 || t->epoch_day >= 367.0)
        return SAT_TLE_FIELD;
    if ((r = decimal(l1, 33, 43, 1, &t->ndot)) || (r = implied(l1, 44, 52, &t->nddot)) ||
        (r = implied(l1, 53, 61, &t->bstar)) || (r = decimal(l2, 8, 16, 0, &t->incl_deg)) ||
        (r = decimal(l2, 17, 25, 0, &t->raan_deg)) || (r = decimal(l2, 34, 42, 0, &t->argp_deg)) ||
        (r = decimal(l2, 43, 51, 0, &t->ma_deg)) || (r = decimal(l2, 52, 63, 0, &t->mean_motion)))
        return r;
    span(l2, 26, 33, &s, &e);
    for (int i = s; i < e; i++) {
        if (l2[i] < '0' || l2[i] > '9')
            return SAT_TLE_FIELD;
        em = em * 10 + (uint64_t)(l2[i] - '0');
    }
    t->ecc = (double)em / pow10i(e - s);
    t->rev = 0;
    for (int i = 63; i < 68; i++)
        if (l2[i] >= '0' && l2[i] <= '9')
            t->rev = t->rev * 10 + (uint32_t)(l2[i] - '0');
    if (t->ecc < 0.0 || t->ecc >= 1.0 || t->mean_motion <= 0.0 || t->incl_deg < 0.0 || t->incl_deg > 180.0)
        return SAT_TLE_ELEMENTS;
    return 0;
}

static double epoch_jd(const struct sat_tle *t)
{
    return JD_UNIX + (double)sat_days_from_civil(t->epoch_year, 1, 1) + t->epoch_day - 1.0;
}

int64_t sat_tle_epoch_ms(const struct sat_tle *t)
{
    return sat_days_from_civil(t->epoch_year, 1, 1) * 86400000LL +
           (int64_t)sm_round((t->epoch_day - 1.0) * 86400000.0);
}

double sat_tle_minutes(const struct sat_tle *t, int64_t unix_ms)
{
    int64_t jan1 = sat_days_from_civil(t->epoch_year, 1, 1) * 86400000LL;

    return (double)(unix_ms - jan1) / 60000.0 - (t->epoch_day - 1.0) * 1440.0;
}

double sat_tle_period_min(const struct sat_tle *t)
{
    return 1440.0 / t->mean_motion;
}

int sat_tle_age(const struct sat_tle *t, int64_t now_ms)
{
    double days = sat_tle_minutes(t, now_ms) / 1440.0;

    return days < -1.0 ? SAT_AGE_FUTURE : days <= 7.0 ? SAT_AGE_FRESH : days <= 30.0 ? SAT_AGE_OLD
                                                                                     : SAT_AGE_STALE;
}

/* ------------------------------------------------------------- the model */

static double xke(void)
{
    return 60.0 / sm_sqrt(RE * RE * RE / MU);
}

static double pow4(double x)
{
    return x * x * x * x;
}

/* (xke / n)^(2/3) */
static double a_of(double n)
{
    double c = sm_cbrt(xke() / n);

    return c * c;
}

static double lcof(double sini, double cosi)
{
    double den = sm_fabs(cosi + 1.0) > 1.5e-12 ? 1.0 + cosi : 1.5e-12;

    return -0.25 * J3OJ2 * sini * (3.0 + 5.0 * cosi) / den;
}

static double gmst_afspc(double epoch)
{
    double ts70 = epoch - 7305.0, ds70 = sm_floor(ts70 + 1.0e-8), tfrac = ts70 - ds70;
    double c1 = 1.72027916940703639e-2, thgr70 = 1.7321343856509374, fk5r = 5.07551419432269442e-15;
    double g = sm_fmod(thgr70 + c1 * ds70 + (c1 + SM_TWO_PI) * tfrac + ts70 * ts70 * fk5r, SM_TWO_PI);

    return g < 0.0 ? g + SM_TWO_PI : g;
}

/* the per-body terms of the lunar-solar theory (DSCOM) */
struct body {
    double s1, s2, s3, s4, s5, s6, s7;
    double z1, z2, z3, z11, z12, z13, z21, z22, z23, z31, z32, z33;
};

#define ZES 0.01675
#define ZEL 0.05490
#define ZNS 1.19459e-5
#define ZNL 1.5835218e-4

static void deep_init(struct sat_orbit *o, double epoch, double xpidot)
{
    const double nm = o->no, em = o->ecco;
    const double snodm = sm_sin(o->nodeo), cnodm = sm_cos(o->nodeo);
    const double sinomm = sm_sin(o->argpo), cosomm = sm_cos(o->argpo);
    const double sinim = sm_sin(o->inclo), cosim = sm_cos(o->inclo);
    const double emsq = em * em, betasq = 1.0 - emsq, rtemsq = sm_sqrt(betasq);
    const double day = epoch + 18261.5;
    double xnodce = sm_fmod(4.5236020 - 9.2422029e-4 * day, SM_TWO_PI);
    double stem = sm_sin(xnodce), ctem = sm_cos(xnodce);
    double zcosil = 0.91375164 - 0.03568096 * ctem, zsinil = sm_sqrt(1.0 - zcosil * zcosil);
    double zsinhl = 0.089683511 * stem / zsinil, zcoshl = sm_sqrt(1.0 - zsinhl * zsinhl);
    double gam = 5.8351514 + 0.0019443680 * day;
    double zx = 0.39785416 * stem / zsinil, zy = zcoshl * ctem + 0.91744867 * zsinhl * stem;
    double geo[2][7];
    struct body b[2];

    zx = gam + sm_atan2(zx, zy) - xnodce;
    /* the sun, then the moon: zcosg zsing zcosi zsini zcosh zsinh cc */
    geo[0][0] = 0.1945905;   geo[0][1] = -0.98088458; geo[0][2] = 0.91744867; geo[0][3] = 0.39785416;
    geo[0][4] = cnodm;       geo[0][5] = snodm;       geo[0][6] = 2.9864797e-6;
    geo[1][0] = sm_cos(zx);  geo[1][1] = sm_sin(zx);  geo[1][2] = zcosil;     geo[1][3] = zsinil;
    geo[1][4] = zcoshl * cnodm + zsinhl * snodm;
    geo[1][5] = snodm * zcoshl - cnodm * zsinhl;
    geo[1][6] = 4.7968065e-7;
    for (int k = 0; k < 2; k++) {
        double zcosg = geo[k][0], zsing = geo[k][1], zcosi = geo[k][2], zsini = geo[k][3];
        double zcosh = geo[k][4], zsinh = geo[k][5], cc = geo[k][6];
        double a1 = zcosg * zcosh + zsing * zcosi * zsinh;
        double a3 = -zsing * zcosh + zcosg * zcosi * zsinh;
        double a7 = -zcosg * zsinh + zsing * zcosi * zcosh;
        double a8 = zsing * zsini;
        double a9 = zsing * zsinh + zcosg * zcosi * zcosh;
        double a10 = zcosg * zsini;
        double a2 = cosim * a7 + sinim * a8, a4 = cosim * a9 + sinim * a10;
        double a5 = -sinim * a7 + cosim * a8, a6 = -sinim * a9 + cosim * a10;
        double x1 = a1 * cosomm + a2 * sinomm, x2 = a3 * cosomm + a4 * sinomm;
        double x3 = -a1 * sinomm + a2 * cosomm, x4 = -a3 * sinomm + a4 * cosomm;
        double x5 = a5 * sinomm, x6 = a6 * sinomm, x7 = a5 * cosomm, x8 = a6 * cosomm;
        struct body *p = &b[k];

        p->z31 = 12.0 * x1 * x1 - 3.0 * x3 * x3;
        p->z32 = 24.0 * x1 * x2 - 6.0 * x3 * x4;
        p->z33 = 12.0 * x2 * x2 - 3.0 * x4 * x4;
        p->z1 = 3.0 * (a1 * a1 + a2 * a2) + p->z31 * emsq;
        p->z2 = 6.0 * (a1 * a3 + a2 * a4) + p->z32 * emsq;
        p->z3 = 3.0 * (a3 * a3 + a4 * a4) + p->z33 * emsq;
        p->z11 = -6.0 * a1 * a5 + emsq * (-24.0 * x1 * x7 - 6.0 * x3 * x5);
        p->z12 = -6.0 * (a1 * a6 + a3 * a5) + emsq * (-24.0 * (x2 * x7 + x1 * x8) - 6.0 * (x3 * x6 + x4 * x5));
        p->z13 = -6.0 * a3 * a6 + emsq * (-24.0 * x2 * x8 - 6.0 * x4 * x6);
        p->z21 = 6.0 * a2 * a5 + emsq * (24.0 * x1 * x5 - 6.0 * x3 * x7);
        p->z22 = 6.0 * (a4 * a5 + a2 * a6) + emsq * (24.0 * (x2 * x5 + x1 * x6) - 6.0 * (x4 * x7 + x3 * x8));
        p->z23 = 6.0 * a4 * a6 + emsq * (24.0 * x2 * x6 - 6.0 * x4 * x8);
        p->z1 = p->z1 + p->z1 + betasq * p->z31;
        p->z2 = p->z2 + p->z2 + betasq * p->z32;
        p->z3 = p->z3 + p->z3 + betasq * p->z33;
        p->s3 = cc / nm;
        p->s2 = -0.5 * p->s3 / rtemsq;
        p->s4 = p->s3 * rtemsq;
        p->s1 = -15.0 * em * p->s4;
        p->s5 = x1 * x3 + x2 * x4;
        p->s6 = x2 * x3 + x1 * x4;
        p->s7 = x2 * x4 - x1 * x3;
    }
    o->zmol = sm_fmod(4.7199672 + 0.22997150 * day - gam, SM_TWO_PI);
    o->zmos = sm_fmod(6.2565837 + 0.017201977 * day, SM_TWO_PI);
    for (int k = 0; k < 2; k++) {
        struct sat_deep_body *d = k ? &o->moon : &o->sun;
        const struct body *p = &b[k];
        double ze = k ? ZEL : ZES;

        d->e2 = 2.0 * p->s1 * p->s6;
        d->e3 = 2.0 * p->s1 * p->s7;
        d->i2 = 2.0 * p->s2 * p->z12;
        d->i3 = 2.0 * p->s2 * (p->z13 - p->z11);
        d->l2 = -2.0 * p->s3 * p->z2;
        d->l3 = -2.0 * p->s3 * (p->z3 - p->z1);
        d->l4 = -2.0 * p->s3 * (-21.0 - 9.0 * emsq) * ze;
        d->gh2 = 2.0 * p->s4 * p->z32;
        d->gh3 = 2.0 * p->s4 * (p->z33 - p->z31);
        d->gh4 = -18.0 * p->s4 * ze;
        d->h2 = -2.0 * p->s2 * p->z22;
        d->h3 = -2.0 * p->s2 * (p->z23 - p->z21);
    }

    /* secular rates (DSINIT) */
    {
        const struct body *s = &b[0], *l = &b[1];
        const double small = 5.2359877e-2;
        int near_eq = o->inclo < small || o->inclo > SM_PI - small;
        double ses = s->s1 * ZNS * s->s5, sis = s->s2 * ZNS * (s->z11 + s->z13);
        double sls = -ZNS * s->s3 * (s->z1 + s->z3 - 14.0 - 6.0 * emsq);
        double sghs = s->s4 * ZNS * (s->z31 + s->z33 - 6.0);
        double shs = near_eq ? 0.0 : -ZNS * s->s2 * (s->z21 + s->z23), sgs, sghl, shll;

        if (sinim != 0.0)
            shs /= sinim;
        sgs = sghs - cosim * shs;
        o->dedt = ses + l->s1 * ZNL * l->s5;
        o->didt = sis + l->s2 * ZNL * (l->z11 + l->z13);
        o->dmdt = sls - ZNL * l->s3 * (l->z1 + l->z3 - 14.0 - 6.0 * emsq);
        sghl = l->s4 * ZNL * (l->z31 + l->z33 - 6.0);
        shll = near_eq ? 0.0 : -ZNL * l->s2 * (l->z21 + l->z23);
        o->domdt = sgs + sghl;
        o->dnodt = shs;
        if (sinim != 0.0) {
            o->domdt -= cosim / sinim * shll;
            o->dnodt += shll / sinim;
        }
    }

    /* resonance */
    o->irez = 0;
    if (nm > 0.0034906585 && nm < 0.0052359877)
        o->irez = 1;
    if (nm >= 8.26e-3 && nm <= 9.24e-3 && em >= 0.5)
        o->irez = 2;
    if (o->irez == 2) {
        double cosisq = cosim * cosim, eoc = em * emsq, aonv = 1.0 / a_of(nm); /* (nm / xke)^(2/3) */
        double g201 = -0.306 - (em - 0.64) * 0.440, g211, g310, g322, g410, g422, g520, g533, g521, g532;
        double sini2 = sinim * sinim, f220, f221, f321, f322, f441, f442, f522, f523, f542, f543;
        double temp1, temp;

        if (em <= 0.65) {
            g211 = 3.616 - 13.2470 * em + 16.2900 * emsq;
            g310 = -19.302 + 117.3900 * em - 228.4190 * emsq + 156.5910 * eoc;
            g322 = -18.9068 + 109.7927 * em - 214.6334 * emsq + 146.5816 * eoc;
            g410 = -41.122 + 242.6940 * em - 471.0940 * emsq + 313.9530 * eoc;
            g422 = -146.407 + 841.8800 * em - 1629.014 * emsq + 1083.4350 * eoc;
            g520 = -532.114 + 3017.977 * em - 5740.032 * emsq + 3708.2760 * eoc;
        } else {
            g211 = -72.099 + 331.819 * em - 508.738 * emsq + 266.724 * eoc;
            g310 = -346.844 + 1582.851 * em - 2415.925 * emsq + 1246.113 * eoc;
            g322 = -342.585 + 1554.908 * em - 2366.899 * emsq + 1215.972 * eoc;
            g410 = -1052.797 + 4758.686 * em - 7193.992 * emsq + 3651.957 * eoc;
            g422 = -3581.690 + 16178.110 * em - 24462.770 * emsq + 12422.520 * eoc;
            g520 = em > 0.715 ? -5149.66 + 29936.92 * em - 54087.36 * emsq + 31324.56 * eoc
                              : 1464.74 - 4664.75 * em + 3763.64 * emsq;
        }
        if (em < 0.7) {
            g533 = -919.22770 + 4988.6100 * em - 9064.7700 * emsq + 5542.21 * eoc;
            g521 = -822.71072 + 4568.6173 * em - 8491.4146 * emsq + 5337.524 * eoc;
            g532 = -853.66600 + 4690.2500 * em - 8624.7700 * emsq + 5341.4 * eoc;
        } else {
            g533 = -37995.780 + 161616.52 * em - 229838.20 * emsq + 109377.94 * eoc;
            g521 = -51752.104 + 218913.95 * em - 309468.16 * emsq + 146349.42 * eoc;
            g532 = -40023.880 + 170470.89 * em - 242699.48 * emsq + 115605.82 * eoc;
        }
        f220 = 0.75 * (1.0 + 2.0 * cosim + cosisq);
        f221 = 1.5 * sini2;
        f321 = 1.875 * sinim * (1.0 - 2.0 * cosim - 3.0 * cosisq);
        f322 = -1.875 * sinim * (1.0 + 2.0 * cosim - 3.0 * cosisq);
        f441 = 35.0 * sini2 * f220;
        f442 = 39.3750 * sini2 * sini2;
        f522 = 9.84375 * sinim * (sini2 * (1.0 - 2.0 * cosim - 5.0 * cosisq) +
                                  0.33333333 * (-2.0 + 4.0 * cosim + 6.0 * cosisq));
        f523 = sinim * (4.92187512 * sini2 * (-2.0 - 4.0 * cosim + 10.0 * cosisq) +
                        6.56250012 * (1.0 + 2.0 * cosim - 3.0 * cosisq));
        f542 = 29.53125 * sinim * (2.0 - 8.0 * cosim + cosisq * (-12.0 + 8.0 * cosim + 10.0 * cosisq));
        f543 = 29.53125 * sinim * (-2.0 - 8.0 * cosim + cosisq * (12.0 + 8.0 * cosim - 10.0 * cosisq));
        temp1 = 3.0 * nm * nm * aonv * aonv;
        temp = temp1 * 1.7891679e-6;
        o->d2201 = temp * f220 * g201;
        o->d2211 = temp * f221 * g211;
        temp1 *= aonv;
        temp = temp1 * 3.7393792e-7;
        o->d3210 = temp * f321 * g310;
        o->d3222 = temp * f322 * g322;
        temp1 *= aonv;
        temp = 2.0 * temp1 * 7.3636953e-9;
        o->d4410 = temp * f441 * g410;
        o->d4422 = temp * f442 * g422;
        temp1 *= aonv;
        temp = temp1 * 1.1428639e-7;
        o->d5220 = temp * f522 * g520;
        o->d5232 = temp * f523 * g532;
        temp = 2.0 * temp1 * 2.1765803e-9;
        o->d5421 = temp * f542 * g521;
        o->d5433 = temp * f543 * g533;
        o->xlamo = sm_fmod(o->mo + o->nodeo + o->nodeo - o->gsto - o->gsto, SM_TWO_PI);
        o->xfact = o->mdot + o->dmdt + 2.0 * (o->nodedot + o->dnodt - RPTIM) - o->no;
    } else if (o->irez == 1) {
        double aonv = 1.0 / a_of(nm);
        double g200 = 1.0 + emsq * (-2.5 + 0.8125 * emsq), g310 = 1.0 + 2.0 * emsq;
        double g300 = 1.0 + emsq * (-6.0 + 6.60937 * emsq);
        double f220 = 0.75 * (1.0 + cosim) * (1.0 + cosim);
        double f311 = 0.9375 * sinim * sinim * (1.0 + 3.0 * cosim) - 0.75 * (1.0 + cosim);
        double f330 = 1.875 * (1.0 + cosim) * (1.0 + cosim) * (1.0 + cosim);
        double del1 = 3.0 * nm * nm * aonv * aonv;

        o->del2 = 2.0 * del1 * f220 * g200 * 1.7891679e-6;
        o->del3 = 3.0 * del1 * f330 * g300 * 2.2123015e-7 * aonv;
        o->del1 = del1 * f311 * g310 * 2.1460748e-6 * aonv;
        o->xlamo = sm_fmod(o->mo + o->nodeo + o->argpo - o->gsto, SM_TWO_PI);
        o->xfact = o->mdot + xpidot - RPTIM + o->dmdt + o->domdt + o->dnodt - o->no;
    }
}

int sat_orbit_init(struct sat_orbit *o, const struct sat_tle *t, int afspc)
{
    const double xpdotp = 1440.0 / SM_TWO_PI;
    double no_kozai = t->mean_motion / xpdotp, ecco = t->ecc, inclo = t->incl_deg * DEG;
    double jd = epoch_jd(t), epoch = jd - 2433281.5;
    double eccsq, omeosq, rteosq, cosio, cosio2, ak, d1, del, adel, ao, sinio, po, con42, posq, rp;
    double ss, qzms2t, sfour, qzms24, perige, pinvsq, tsi, eta, etasq, eeta, psisq, coef, coef1;
    double cc2, cc3, cosio4, temp1, temp2, temp3, xhdot1, xpidot;
    double r[3], v[3];

    *o = (struct sat_orbit){ 0 };
    o->tle = *t;
    o->afspc = afspc;
    o->ecco = ecco;
    o->inclo = inclo;
    o->nodeo = t->raan_deg * DEG;
    o->argpo = t->argp_deg * DEG;
    o->mo = t->ma_deg * DEG;
    o->bstar = t->bstar;

    eccsq = ecco * ecco;
    omeosq = 1.0 - eccsq;
    rteosq = sm_sqrt(omeosq);
    cosio = sm_cos(inclo);
    cosio2 = cosio * cosio;
    ak = a_of(no_kozai);
    d1 = 0.75 * J2 * (3.0 * cosio2 - 1.0) / (rteosq * omeosq);
    del = d1 / (ak * ak);
    adel = ak * (1.0 - del * del - del * (1.0 / 3.0 + 134.0 * del * del / 81.0));
    del = d1 / (adel * adel);
    o->no = no_kozai / (1.0 + del);
    ao = a_of(o->no);
    sinio = sm_sin(inclo);
    po = ao * omeosq;
    con42 = 1.0 - 5.0 * cosio2;
    o->con41 = -con42 - cosio2 - cosio2;
    posq = po * po;
    rp = ao * (1.0 - ecco);
    o->gsto = afspc ? gmst_afspc(epoch) : sat_gmst_jd(jd);

    ss = 78.0 / RE + 1.0;
    qzms2t = pow4((120.0 - 78.0) / RE);
    o->isimp = rp < 220.0 / RE + 1.0;
    sfour = ss;
    qzms24 = qzms2t;
    perige = (rp - 1.0) * RE;
    if (perige < 156.0) {
        sfour = perige - 78.0;
        if (perige < 98.0)
            sfour = 20.0;
        qzms24 = pow4((120.0 - sfour) / RE);
        sfour = sfour / RE + 1.0;
    }
    pinvsq = 1.0 / posq;
    tsi = 1.0 / (ao - sfour);
    eta = ao * ecco * tsi;
    o->eta = eta;
    etasq = eta * eta;
    eeta = ecco * eta;
    psisq = sm_fabs(1.0 - etasq);
    coef = qzms24 * pow4(tsi);
    coef1 = coef / (psisq * psisq * psisq * sm_sqrt(psisq));
    cc2 = coef1 * o->no * (ao * (1.0 + 1.5 * etasq + eeta * (4.0 + etasq)) +
                           0.375 * J2 * tsi / psisq * o->con41 * (8.0 + 3.0 * etasq * (8.0 + etasq)));
    o->cc1 = o->bstar * cc2;
    cc3 = ecco > 1.0e-4 ? -2.0 * coef * tsi * J3OJ2 * o->no * sinio / ecco : 0.0;
    o->x1mth2 = 1.0 - cosio2;
    o->cc4 = 2.0 * o->no * coef1 * ao * omeosq *
             (eta * (2.0 + 0.5 * etasq) + ecco * (0.5 + 2.0 * etasq) -
              J2 * tsi / (ao * psisq) *
                  (-3.0 * o->con41 * (1.0 - 2.0 * eeta + etasq * (1.5 - 0.5 * eeta)) +
                   0.75 * o->x1mth2 * (2.0 * etasq - eeta * (1.0 + etasq)) * sm_cos(2.0 * o->argpo)));
    o->cc5 = 2.0 * coef1 * ao * omeosq * (1.0 + 2.75 * (etasq + eeta) + eeta * etasq);
    cosio4 = cosio2 * cosio2;
    temp1 = 1.5 * J2 * pinvsq * o->no;
    temp2 = 0.5 * temp1 * J2 * pinvsq;
    temp3 = -0.46875 * J4 * pinvsq * pinvsq * o->no;
    o->mdot = o->no + 0.5 * temp1 * rteosq * o->con41 +
              0.0625 * temp2 * rteosq * (13.0 - 78.0 * cosio2 + 137.0 * cosio4);
    o->argpdot = -0.5 * temp1 * con42 + 0.0625 * temp2 * (7.0 - 114.0 * cosio2 + 395.0 * cosio4) +
                 temp3 * (3.0 - 36.0 * cosio2 + 49.0 * cosio4);
    xhdot1 = -temp1 * cosio;
    o->nodedot = xhdot1 + (0.5 * temp2 * (4.0 - 19.0 * cosio2) + 2.0 * temp3 * (3.0 - 7.0 * cosio2)) * cosio;
    xpidot = o->argpdot + o->nodedot;
    o->omgcof = o->bstar * cc3 * sm_cos(o->argpo);
    o->xmcof = ecco > 1.0e-4 ? -X2O3 * coef * o->bstar / eeta : 0.0;
    o->nodecf = 3.5 * omeosq * xhdot1 * o->cc1;
    o->t2cof = 1.5 * o->cc1;
    o->xlcof = lcof(sinio, cosio);
    o->aycof = -0.5 * J3OJ2 * sinio;
    {
        double dm = 1.0 + eta * sm_cos(o->mo);

        o->delmo = dm * dm * dm;
    }
    o->sinmao = sm_sin(o->mo);
    o->x7thm1 = 7.0 * cosio2 - 1.0;

    if (SM_TWO_PI / o->no >= 225.0) {
        o->deep = 1;
        o->isimp = 1;
        deep_init(o, epoch, xpidot);
    }
    if (!o->isimp) {
        double cc1sq = o->cc1 * o->cc1, temp;

        o->d2 = 4.0 * ao * tsi * cc1sq;
        temp = o->d2 * tsi * o->cc1 / 3.0;
        o->d3 = (17.0 * ao + sfour) * temp;
        o->d4 = 0.5 * temp * ao * tsi * (221.0 * ao + 31.0 * sfour) * o->cc1;
        o->t3cof = o->d2 + 2.0 * cc1sq;
        o->t4cof = 0.25 * (3.0 * o->d3 + o->cc1 * (12.0 * o->d2 + 10.0 * cc1sq));
        o->t5cof = 0.2 * (3.0 * o->d4 + 12.0 * o->cc1 * o->d3 + 6.0 * o->d2 * o->d2 +
                          15.0 * cc1sq * (2.0 * o->d2 + cc1sq));
    }
    return sat_orbit_prop(o, 0.0, r, v);
}

/* the deep-space secular terms and resonance integration (DSPACE), from
 * the epoch every time */
static void deep_secular(const struct sat_orbit *o, double t, double *em, double *argpm, double *inclm,
                         double *mm, double *nodem, double *nm)
{
    const double fasx2 = 0.13130908, fasx4 = 2.8843198, fasx6 = 0.37448087;
    const double g22 = 5.7686396, g32 = 0.95240898, g44 = 1.8014998, g52 = 1.0508330, g54 = 4.4108898;
    const double stepp = 720.0, step2 = 259200.0;
    double theta, delt, atime = 0.0, xni = o->no, xli = o->xlamo, xndt, xldot, xnddt, ft;

    *em += o->dedt * t;
    *inclm += o->didt * t;
    *argpm += o->domdt * t;
    *nodem += o->dnodt * t;
    *mm += o->dmdt * t;
    if (!o->irez)
        return;
    theta = sm_fmod(o->gsto + t * RPTIM, SM_TWO_PI);
    delt = t > 0.0 ? stepp : -stepp;
    for (;;) {
        if (o->irez != 2) {
            xndt = o->del1 * sm_sin(xli - fasx2) + o->del2 * sm_sin(2.0 * (xli - fasx4)) +
                   o->del3 * sm_sin(3.0 * (xli - fasx6));
            xldot = xni + o->xfact;
            xnddt = o->del1 * sm_cos(xli - fasx2) + 2.0 * o->del2 * sm_cos(2.0 * (xli - fasx4)) +
                    3.0 * o->del3 * sm_cos(3.0 * (xli - fasx6));
            xnddt *= xldot;
        } else {
            double xomi = o->argpo + o->argpdot * atime, x2omi = xomi + xomi, x2li = xli + xli;

            xndt = o->d2201 * sm_sin(x2omi + xli - g22) + o->d2211 * sm_sin(xli - g22) +
                   o->d3210 * sm_sin(xomi + xli - g32) + o->d3222 * sm_sin(-xomi + xli - g32) +
                   o->d4410 * sm_sin(x2omi + x2li - g44) + o->d4422 * sm_sin(x2li - g44) +
                   o->d5220 * sm_sin(xomi + xli - g52) + o->d5232 * sm_sin(-xomi + xli - g52) +
                   o->d5421 * sm_sin(xomi + x2li - g54) + o->d5433 * sm_sin(-xomi + x2li - g54);
            xldot = xni + o->xfact;
            xnddt = o->d2201 * sm_cos(x2omi + xli - g22) + o->d2211 * sm_cos(xli - g22) +
                    o->d3210 * sm_cos(xomi + xli - g32) + o->d3222 * sm_cos(-xomi + xli - g32) +
                    o->d5220 * sm_cos(xomi + xli - g52) + o->d5232 * sm_cos(-xomi + xli - g52) +
                    2.0 * (o->d4410 * sm_cos(x2omi + x2li - g44) + o->d4422 * sm_cos(x2li - g44) +
                           o->d5421 * sm_cos(xomi + x2li - g54) + o->d5433 * sm_cos(-xomi + x2li - g54));
            xnddt *= xldot;
        }
        if (sm_fabs(t - atime) >= stepp) {
            xli += xldot * delt + xndt * step2;
            xni += xndt * delt + xnddt * step2;
            atime += delt;
        } else {
            ft = t - atime;
            break;
        }
    }
    *nm = xni + xndt * ft + xnddt * ft * ft * 0.5;
    {
        double xl = xli + xldot * ft + xndt * ft * ft * 0.5;

        *mm = o->irez != 1 ? xl - 2.0 * *nodem + 2.0 * theta : xl - *nodem - *argpm + theta;
    }
}

static void deep_periodics(const struct sat_orbit *o, double t, double *ep, double *inclp, double *nodep,
                           double *argpp, double *mp)
{
    double f[2][5];

    for (int k = 0; k < 2; k++) {
        const struct sat_deep_body *c = k ? &o->moon : &o->sun;
        double zm = (k ? o->zmol : o->zmos) + (k ? ZNL : ZNS) * t;
        double zf = zm + 2.0 * (k ? ZEL : ZES) * sm_sin(zm), sinzf = sm_sin(zf);
        double f2 = 0.5 * sinzf * sinzf - 0.25, f3 = -0.5 * sinzf * sm_cos(zf);

        f[k][0] = c->e2 * f2 + c->e3 * f3;
        f[k][1] = c->i2 * f2 + c->i3 * f3;
        f[k][2] = c->l2 * f2 + c->l3 * f3 + c->l4 * sinzf;
        f[k][3] = c->gh2 * f2 + c->gh3 * f3 + c->gh4 * sinzf;
        f[k][4] = c->h2 * f2 + c->h3 * f3;
    }
    {
        double pe = f[0][0] + f[1][0], pinc = f[0][1] + f[1][1], pl = f[0][2] + f[1][2];
        double pgh = f[0][3] + f[1][3], ph = f[0][4] + f[1][4], sinip, cosip;

        *inclp += pinc;
        *ep += pe;
        sinip = sm_sin(*inclp);
        cosip = sm_cos(*inclp);
        if (*inclp >= 0.2) {
            ph /= sinip;
            pgh -= cosip * ph;
            *argpp += pgh;
            *nodep += ph;
            *mp += pl;
        } else {
            /* Lyddane: through the node's vector */
            double sinop = sm_sin(*nodep), cosop = sm_cos(*nodep);
            double alfdp = sinip * sinop + ph * cosop + pinc * cosip * sinop;
            double betdp = sinip * cosop - ph * sinop + pinc * cosip * cosop;
            double xls, xnoh;

            *nodep = sm_fmod(*nodep, SM_TWO_PI);
            if (*nodep < 0.0 && o->afspc)
                *nodep += SM_TWO_PI;
            xls = *mp + *argpp + cosip * *nodep + pl + pgh - pinc * *nodep * sinip;
            xnoh = *nodep;
            *nodep = sm_atan2(alfdp, betdp);
            if (*nodep < 0.0 && o->afspc)
                *nodep += SM_TWO_PI;
            if (sm_fabs(xnoh - *nodep) > SM_PI)
                *nodep += *nodep < xnoh ? SM_TWO_PI : -SM_TWO_PI;
            *mp += pl;
            *argpp = xls - *mp - cosip * *nodep;
        }
    }
}

int sat_orbit_prop(const struct sat_orbit *o, double t, double r[3], double v[3])
{
    const double k = xke(), vkm = RE * k / 60.0;
    double xmdf = o->mo + o->mdot * t, argpdf = o->argpo + o->argpdot * t, nodedf = o->nodeo + o->nodedot * t;
    double argpm = argpdf, mm = xmdf, t2 = t * t, nodem = nodedf + o->nodecf * t2;
    double tempa = 1.0 - o->cc1 * t, tempe = o->bstar * o->cc4 * t, templ = o->t2cof * t2;
    double nm, em, inclm, am, xlm, ep, xincp, argpp, nodep, mp, sinip, cosip, aycof, xlcof;
    double con41 = o->con41, x1mth2 = o->x1mth2, x7thm1 = o->x7thm1;
    double axnl, aynl, xl, u, eo1, tem5 = 9999.9, sineo1 = 0.0, coseo1 = 0.0, temp;
    double ecose, esine, el2, pl, rl, rdotl, rvdotl, betal, sinu, cosu, su, sin2u, cos2u, temp1, temp2;
    double mrt, xnode, xinc, mvt, rvdot, sinsu, cossu, snod, cnod, sini, cosi, xmx, xmy, ux, uy, uz, vx, vy, vz;

    if (!o->isimp) {
        double delomg = o->omgcof * t, dm = 1.0 + o->eta * sm_cos(xmdf);
        double delm = o->xmcof * (dm * dm * dm - o->delmo), t3 = t2 * t, t4 = t3 * t;

        temp = delomg + delm;
        mm = xmdf + temp;
        argpm = argpdf - temp;
        tempa = tempa - o->d2 * t2 - o->d3 * t3 - o->d4 * t4;
        tempe += o->bstar * o->cc5 * (sm_sin(mm) - o->sinmao);
        templ = templ + o->t3cof * t3 + t4 * (o->t4cof + t * o->t5cof);
    }
    nm = o->no;
    em = o->ecco;
    inclm = o->inclo;
    if (o->deep)
        deep_secular(o, t, &em, &argpm, &inclm, &mm, &nodem, &nm);
    if (nm <= 0.0)
        return SAT_E_MOTION;
    am = a_of(nm) * tempa * tempa;
    nm = k / (am * sm_sqrt(am));
    em -= tempe;
    if (em >= 1.0 || em < -0.001)
        return SAT_E_ECC;
    if (em < 1.0e-6)
        em = 1.0e-6;
    mm += o->no * templ;
    xlm = mm + argpm + nodem;
    nodem = sm_fmod(nodem, SM_TWO_PI);
    argpm = sm_fmod(argpm, SM_TWO_PI);
    xlm = sm_fmod(xlm, SM_TWO_PI);
    mm = sm_fmod(xlm - argpm - nodem, SM_TWO_PI);

    ep = em;
    xincp = inclm;
    argpp = argpm;
    nodep = nodem;
    mp = mm;
    sinip = sm_sin(inclm);
    cosip = sm_cos(inclm);
    aycof = o->aycof;
    xlcof = o->xlcof;
    if (o->deep) {
        double cosisq;

        deep_periodics(o, t, &ep, &xincp, &nodep, &argpp, &mp);
        if (xincp < 0.0) {
            xincp = -xincp;
            nodep += SM_PI;
            argpp -= SM_PI;
        }
        if (ep < 0.0 || ep > 1.0)
            return SAT_E_PECC;
        sinip = sm_sin(xincp);
        cosip = sm_cos(xincp);
        aycof = -0.5 * J3OJ2 * sinip;
        xlcof = lcof(sinip, cosip);
        cosisq = cosip * cosip;
        con41 = 3.0 * cosisq - 1.0;
        x1mth2 = 1.0 - cosisq;
        x7thm1 = 7.0 * cosisq - 1.0;
    }

    axnl = ep * sm_cos(argpp);
    temp = 1.0 / (am * (1.0 - ep * ep));
    aynl = ep * sm_sin(argpp) + temp * aycof;
    xl = mp + argpp + nodep + temp * xlcof * axnl;

    /* Kepler's equation, Newton steps of at most 0.95 rad */
    u = sm_fmod(xl - nodep, SM_TWO_PI);
    eo1 = u;
    for (int ktr = 1; sm_fabs(tem5) >= 1.0e-12 && ktr <= 10; ktr++) {
        sineo1 = sm_sin(eo1);
        coseo1 = sm_cos(eo1);
        tem5 = 1.0 - coseo1 * axnl - sineo1 * aynl;
        tem5 = (u - aynl * coseo1 + axnl * sineo1 - eo1) / tem5;
        if (sm_fabs(tem5) >= 0.95)
            tem5 = tem5 > 0.0 ? 0.95 : -0.95;
        eo1 += tem5;
    }

    ecose = axnl * coseo1 + aynl * sineo1;
    esine = axnl * sineo1 - aynl * coseo1;
    el2 = axnl * axnl + aynl * aynl;
    pl = am * (1.0 - el2);
    if (pl < 0.0)
        return SAT_E_SEMILAT;
    rl = am * (1.0 - ecose);
    rdotl = sm_sqrt(am) * esine / rl;
    rvdotl = sm_sqrt(pl) / rl;
    betal = sm_sqrt(1.0 - el2);
    temp = esine / (1.0 + betal);
    sinu = am / rl * (sineo1 - aynl - axnl * temp);
    cosu = am / rl * (coseo1 - axnl + aynl * temp);
    su = sm_atan2(sinu, cosu);
    sin2u = (cosu + cosu) * sinu;
    cos2u = 1.0 - 2.0 * sinu * sinu;
    temp = 1.0 / pl;
    temp1 = 0.5 * J2 * temp;
    temp2 = temp1 * temp;

    mrt = rl * (1.0 - 1.5 * temp2 * betal * con41) + 0.5 * temp1 * x1mth2 * cos2u;
    su -= 0.25 * temp2 * x7thm1 * sin2u;
    xnode = nodep + 1.5 * temp2 * cosip * sin2u;
    xinc = xincp + 1.5 * temp2 * cosip * sinip * cos2u;
    mvt = rdotl - nm * temp1 * x1mth2 * sin2u / k;
    rvdot = rvdotl + nm * temp1 * (x1mth2 * cos2u + 1.5 * con41) / k;

    sinsu = sm_sin(su);
    cossu = sm_cos(su);
    snod = sm_sin(xnode);
    cnod = sm_cos(xnode);
    sini = sm_sin(xinc);
    cosi = sm_cos(xinc);
    xmx = -snod * cosi;
    xmy = cnod * cosi;
    ux = xmx * sinsu + cnod * cossu;
    uy = xmy * sinsu + snod * cossu;
    uz = sini * sinsu;
    vx = xmx * cossu - cnod * sinsu;
    vy = xmy * cossu - snod * sinsu;
    vz = sini * cossu;
    if (mrt < 1.0)
        return SAT_E_DECAYED;
    r[0] = mrt * ux * RE;
    r[1] = mrt * uy * RE;
    r[2] = mrt * uz * RE;
    v[0] = (mvt * ux + rvdot * vx) * vkm;
    v[1] = (mvt * uy + rvdot * vy) * vkm;
    v[2] = (mvt * uz + rvdot * vz) * vkm;
    return 0;
}

int sat_orbit_at(const struct sat_orbit *o, int64_t unix_ms, double r[3], double v[3])
{
    return sat_orbit_prop(o, sat_tle_minutes(&o->tle, unix_ms), r, v);
}
