/* Four floats at a time for the vocoders: NEON on the ARM, GCC's vector types on the PC, so that the host tests
 * run the same code.
 *
 * Only for results that stay the same to the last bit: each lane does what the plain C did for one sample, lag or
 * codebook entry, in the same order. No sum is split over lanes. (NEON rounds to nearest as the VFP does; it takes
 * numbers under 1.2e-38 as 0, which no level in here comes near.) v4_mla() is a product rounded, then a sum
 * rounded: the Cortex-A9's VMLA is not fused. */
#ifndef VSIMD_H
#define VSIMD_H

#include <stdint.h>

#ifdef __ARM_NEON
#include <arm_neon.h>

typedef float32x4_t v4f;
typedef uint32x4_t v4m;                 /* a lane all ones or 0 */

static inline v4f v4_ld(const float *p) { return vld1q_f32(p); }
static inline void v4_st(float *p, v4f a) { vst1q_f32(p, a); }
static inline v4f v4_dup(float x) { return vdupq_n_f32(x); }
static inline v4f v4_add(v4f a, v4f b) { return vaddq_f32(a, b); }
static inline v4f v4_sub(v4f a, v4f b) { return vsubq_f32(a, b); }
static inline v4f v4_mul(v4f a, v4f b) { return vmulq_f32(a, b); }
static inline v4f v4_mla(v4f s, v4f a, v4f b) { return vmlaq_f32(s, a, b); }
static inline v4f v4_mls(v4f s, v4f a, v4f b) { return vmlsq_f32(s, a, b); }
static inline v4f v4_abs(v4f a) { return vabsq_f32(a); }
static inline v4f v4_trunc(v4f a) { return vcvtq_f32_s32(vcvtq_s32_f32(a)); }   /* |a| < 2^31 */
static inline v4m v4_gt(v4f a, v4f b) { return vcgtq_f32(a, b); }
static inline v4f v4_sel(v4m m, v4f a, v4f b) { return vbslq_f32(m, a, b); }    /* m ? a : b */
static inline v4f v4_and(v4m m, v4f a)
{
    return vreinterpretq_f32_u32(vandq_u32(m, vreinterpretq_u32_f32(a)));
}
/* |a| with the sign of s */
static inline v4f v4_copysign(v4f a, v4f s) { return vbslq_f32(vdupq_n_u32(0x80000000u), s, a); }
static inline v4m v4_ldmask(const uint32_t *p) { return vld1q_u32(p); }
static inline v4m v4_dupmask(uint32_t x) { return vdupq_n_u32(x); }
static inline v4m v4_xor(v4m a, v4m b) { return veorq_u32(a, b); }
/* the lanes the other way round */
static inline v4f v4_rev(v4f a)
{
    a = vrev64q_f32(a);
    return vcombine_f32(vget_high_f32(a), vget_low_f32(a));
}
/* the whole numbers of a, rounded towards 0 */
static inline void v4_sti(int32_t *p, v4f a) { vst1q_s32(p, vcvtq_s32_f32(a)); }
/* s[0] += {a[i], b[i]}, s[1] += {c[i], d[i]} for i = 0 .. n - 1 in turn; n = 1 .. 4 */
typedef float32x2_t v2f;
static inline __attribute__((always_inline)) void v4_rows_add(v2f s[2], v4f a, v4f b, v4f c, v4f d, int n)
{
    float32x4x2_t p = vzipq_f32(a, b), q = vzipq_f32(c, d);

    s[0] = vadd_f32(s[0], vget_low_f32(p.val[0]));
    s[1] = vadd_f32(s[1], vget_low_f32(q.val[0]));
    if (n > 1) {
        s[0] = vadd_f32(s[0], vget_high_f32(p.val[0]));
        s[1] = vadd_f32(s[1], vget_high_f32(q.val[0]));
    }
    if (n > 2) {
        s[0] = vadd_f32(s[0], vget_low_f32(p.val[1]));
        s[1] = vadd_f32(s[1], vget_low_f32(q.val[1]));
    }
    if (n > 3) {
        s[0] = vadd_f32(s[0], vget_high_f32(p.val[1]));
        s[1] = vadd_f32(s[1], vget_high_f32(q.val[1]));
    }
}
static inline v2f v2_dup(float x) { return vdup_n_f32(x); }
static inline void v2_st(float *p, v2f a) { vst1_f32(p, a); }
/* four entries of 3 / 4 floats, a lane each */
static inline void v4_ld3(const float *p, v4f v[3])
{
    float32x4x3_t t = vld3q_f32(p);

    v[0] = t.val[0];
    v[1] = t.val[1];
    v[2] = t.val[2];
}
static inline void v4_ld4(const float *p, v4f v[4])
{
    float32x4x4_t t = vld4q_f32(p);

    v[0] = t.val[0];
    v[1] = t.val[1];
    v[2] = t.val[2];
    v[3] = t.val[3];
}
/* {p[0] w0 + p[1] w1, the same of q, r, s}; w = {w0, w1, w0, w1} */
static inline v4f v4_pairs(const float *p, const float *q, const float *r, const float *s, v4f w)
{
    float32x4_t a = vmulq_f32(vcombine_f32(vld1_f32(p), vld1_f32(q)), w);
    float32x4_t b = vmulq_f32(vcombine_f32(vld1_f32(r), vld1_f32(s)), w);

    return vcombine_f32(vpadd_f32(vget_low_f32(a), vget_high_f32(a)), vpadd_f32(vget_low_f32(b), vget_high_f32(b)));
}

#else

typedef float v4f __attribute__((vector_size(16)));
typedef float v4f_mem __attribute__((vector_size(16), aligned(4), may_alias));
typedef uint32_t v4m __attribute__((vector_size(16)));
typedef uint32_t v4m_mem __attribute__((vector_size(16), aligned(4), may_alias));
typedef int32_t v4s __attribute__((vector_size(16)));

static inline v4f v4_ld(const float *p) { return *(const v4f_mem *)p; }
static inline void v4_st(float *p, v4f a) { *(v4f_mem *)p = a; }
static inline v4f v4_dup(float x) { return (v4f){x, x, x, x}; }
static inline v4f v4_add(v4f a, v4f b) { return a + b; }
static inline v4f v4_sub(v4f a, v4f b) { return a - b; }
static inline v4f v4_mul(v4f a, v4f b) { return a * b; }
static inline v4f v4_mla(v4f s, v4f a, v4f b) { return s + a * b; }
static inline v4f v4_mls(v4f s, v4f a, v4f b) { return s - a * b; }
static inline v4f v4_abs(v4f a) { return (v4f)((v4m)a & 0x7FFFFFFFu); }
static inline v4f v4_trunc(v4f a) { return __builtin_convertvector(__builtin_convertvector(a, v4s), v4f); }
static inline v4m v4_gt(v4f a, v4f b) { return (v4m)(a > b); }
static inline v4f v4_sel(v4m m, v4f a, v4f b) { return (v4f)((m & (v4m)a) | (~m & (v4m)b)); }
static inline v4f v4_and(v4m m, v4f a) { return (v4f)(m & (v4m)a); }
static inline v4f v4_copysign(v4f a, v4f s)
{
    return (v4f)(((v4m)a & 0x7FFFFFFFu) | ((v4m)s & 0x80000000u));
}
static inline v4m v4_ldmask(const uint32_t *p) { return *(const v4m_mem *)p; }
static inline v4m v4_dupmask(uint32_t x) { return (v4m){x, x, x, x}; }
static inline v4m v4_xor(v4m a, v4m b) { return a ^ b; }
static inline void v4_sti(int32_t *p, v4f a)
{
    for (int i = 0; i < 4; i++) {
        p[i] = (int32_t)a[i];
    }
}
typedef struct {
    float x[2];
} v2f;
static inline void v4_rows_add(v2f s[2], v4f a, v4f b, v4f c, v4f d, int n)
{
    for (int i = 0; i < n; i++) {
        s[0].x[0] += a[i];
        s[0].x[1] += b[i];
        s[1].x[0] += c[i];
        s[1].x[1] += d[i];
    }
}
static inline v2f v2_dup(float x) { return (v2f){{x, x}}; }
static inline void v2_st(float *p, v2f a)
{
    p[0] = a.x[0];
    p[1] = a.x[1];
}
static inline v4f v4_rev(v4f a) { return (v4f){a[3], a[2], a[1], a[0]}; }
static inline void v4_ld3(const float *p, v4f v[3])
{
    for (int i = 0; i < 3; i++) {
        v[i] = (v4f){p[i], p[3 + i], p[6 + i], p[9 + i]};
    }
}
static inline void v4_ld4(const float *p, v4f v[4])
{
    for (int i = 0; i < 4; i++) {
        v[i] = (v4f){p[i], p[4 + i], p[8 + i], p[12 + i]};
    }
}
static inline v4f v4_pairs(const float *p, const float *q, const float *r, const float *s, v4f w)
{
    return (v4f){p[0] * w[0] + p[1] * w[1], q[0] * w[0] + q[1] * w[1], r[0] * w[0] + r[1] * w[1],
                 s[0] * w[0] + s[1] * w[1]};
}
#endif

/* ---- vmath.c's sine for a lane each: the same operations in the same order, so the same bits ---- */

/* vm_floor() */
static inline v4f v4_floor(v4f x)
{
    v4f t = v4_trunc(x);

    t = v4_sub(t, v4_and(v4_gt(t, x), v4_dup(1.0f)));
    return v4_sel(v4_gt(v4_dup(8388608.0f), v4_abs(x)), t, x);
}

/* vm_sin() of n vectors in v[], in place. The callers give two or three: the steps of one fill the waits of the
   other (a product or a sum is ready some 5 cycles after it starts) */
static inline __attribute__((always_inline)) void v4_sin(v4f *v, int n)
{
    static const float C[6] = {1.0f / 156, 1.0f / 110, 1.0f / 72, 1.0f / 42, 1.0f / 20, 1.0f / 6};
    const v4f one = v4_dup(1.0f), pi = v4_dup(3.14159265358979f), half_pi = v4_dup(0.5f * 3.14159265358979f);
    const v4f two_pi = v4_dup(6.28318530717959f), inv = v4_dup(1.0f / 6.28318530717959f), half = v4_dup(0.5f);
    v4f x2[3], p[3];

    for (int i = 0; i < n; i++) {
        v4f x = v[i];

        x = v4_mls(x, two_pi, v4_floor(v4_mla(half, x, inv)));  /* to [-pi, pi] */
        /* sin(+-pi - x) = sin(x) outside +-pi/2 */
        v[i] = v4_sel(v4_gt(v4_abs(x), half_pi), v4_sub(v4_copysign(pi, x), x), x);
    }
    for (int i = 0; i < n; i++) {
        x2[i] = v4_mul(v[i], v[i]);
        p[i] = v4_mls(one, x2[i], v4_dup(1.0f / 210));
    }
#pragma GCC unroll 6
    for (int k = 0; k < 6; k++) {
        const v4f c = v4_dup(C[k]);

        for (int i = 0; i < n; i++) {
            p[i] = v4_mls(one, v4_mul(x2[i], c), p[i]);
        }
    }
    for (int i = 0; i < n; i++) {
        v[i] = v4_mul(v[i], p[i]);
    }
}

/* vm_cos() */
static inline __attribute__((always_inline)) void v4_cos(v4f *v, int n)
{
    for (int i = 0; i < n; i++) {
        v[i] = v4_add(v[i], v4_dup(0.5f * 3.14159265358979f));
    }
    v4_sin(v, n);
}

#endif
