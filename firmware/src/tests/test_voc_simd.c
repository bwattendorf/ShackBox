/* vocoder/vsimd.h: four lanes give the bits the plain C gives (here with GCC's vector types; the NEON's are
 * checked on the radio by "voc bench": the CRCs of tests/voc_bench_pc.c). Exact, not near: the encoded frames
 * must not change. And the DCTs' cosine table (ambe_parms.c) against vm_cos() for every term. */
#include <string.h>
#include "host.h"
#include "ambe.h"
#include "ambe_tables.h"
#include "vmath.h"
#include "vsimd.h"

static uint32_t bits(float x)
{
    uint32_t u;

    memcpy(&u, &x, sizeof u);
    return u;
}

static void test_trig(void)
{
    static const float scale[] = { 1.0f, 7.0f, 500.0f, 60000.0f, 9.0e7f };
    uint32_t rng = 1;
    int bad = 0;

    for (int k = 0; k < 50000; k++) {
        float x[8], s[8], c[8], f[4];
        v4f v[2], w[2];

        for (int i = 0; i < 8; i++) {
            rng = rng * 1664525u + 1013904223u;
            x[i] = (float)(int32_t)rng * (1.0f / 2147483648.0f) * scale[k % 5];
        }
        if (k == 0) {                   /* the edges */
            x[0] = 0.0f;
            x[1] = 0.5f * VM_PI;
            x[2] = -0.5f * VM_PI;
            x[3] = VM_PI;
            x[4] = -VM_PI;
        }
        v[0] = w[0] = v4_ld(x);
        v[1] = w[1] = v4_ld(x + 4);
        v4_st(f, v4_floor(v[0]));
        v4_sin(v, 2);
        v4_cos(w, 2);
        for (int i = 0; i < 2; i++) {
            v4_st(s + 4 * i, v[i]);
            v4_st(c + 4 * i, w[i]);
        }
        for (int i = 0; i < 8; i++)
            bad += bits(s[i]) != bits(vm_sin(x[i])) || bits(c[i]) != bits(vm_cos(x[i]));
        for (int i = 0; i < 4; i++)
            bad += f[i] != vm_floor(x[i]);
    }
    CHECK_EQ(bad, 0);
}

static void test_lanes(void)
{
    float a[16], o[4], s[4], want[4];
    v4f v[4];
    v2f sum[2];

    for (int i = 0; i < 16; i++)
        a[i] = (float)(i * i) + 0.25f;
    v4_ld3(a, v);
    v4_st(o, v[1]);
    CHECK(o[0] == a[1] && o[1] == a[4] && o[2] == a[7] && o[3] == a[10]);
    v4_ld4(a, v);
    v4_st(o, v[2]);
    CHECK(o[0] == a[2] && o[1] == a[6] && o[2] == a[10] && o[3] == a[14]);
    v4_st(o, v4_rev(v4_ld(a)));
    CHECK(o[0] == a[3] && o[1] == a[2] && o[2] == a[1] && o[3] == a[0]);
    for (int n = 1; n <= 4; n++) {      /* only the first n of each */
        sum[0] = sum[1] = v2_dup(1.0f);
        v4_rows_add(sum, v4_ld(a), v4_ld(a + 4), v4_ld(a + 8), v4_ld(a + 12), n);
        v2_st(s, sum[0]);
        v2_st(s + 2, sum[1]);
        for (int r = 0; r < 4; r++) {
            want[r] = 1.0f;
            for (int i = 0; i < n; i++)
                want[r] += a[4 * r + i];
        }
        CHECK(!memcmp(s, want, sizeof s));
    }
}

static void test_dct_table(void)
{
    ambe_parms p;
    int bad = 0;

    ambe_parms_init(&p);
    for (int L = 9; L <= 56; L++)       /* the table holds every block there is */
        for (int i = 0; i < 4; i++)
            CHECK(AmbeLmprbl[L][i] >= 1 && AmbeLmprbl[L][i] <= AMBE_JMAX);
    for (int J = 1; J <= AMBE_JMAX; J++)
        for (int k = 0; k < AMBE_KMAX; k++)
            for (int j = 1; j <= J; j++)
                bad += bits(ambe_dct_cos(J, k)[j - 1]) !=
                       bits(vm_cos(3.14159265358979323846 * k * (j - 0.5) / J));
    CHECK_EQ(bad, 0);
}

int main(void)
{
    test_trig();
    test_lanes();
    test_dct_table();
    return check_done("voc_simd");
}
