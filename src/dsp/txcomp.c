/* SSB's speech compressor: see txcomp.h */

#include "txcomp.h"

/* 10^(1.5 k / 20): the most gain at level k */
static const float comp_most[COMP_LEVELS + 1] = {
  1.0f, 1.1885f, 1.4125f, 1.6788f, 1.9953f, 2.3714f,
  2.8184f, 3.3497f, 3.9811f, 4.7315f, 5.6234f
};
#define COMP_UP 0.0206f         /* the envelope's rise: 1 ms at 48 kHz */
#define COMP_DOWN 0.000139f     /* its fall: 150 ms */

static int comp_lvl;
static float comp_env;

void txcomp_word(int w)
{
  int v = w & 0xFF;

  comp_lvl = v > COMP_LEVELS ? COMP_LEVELS : v;
}

void txcomp_reset(void)
{
  comp_env = 0.0f;
}

float txcomp_run(float a)
{
  float m = a < 0.0f ? -a : a, most, g;

  if (!comp_lvl)
    return a;
  comp_env += (m > comp_env ? COMP_UP : COMP_DOWN) * (m - comp_env);
  most = comp_most[comp_lvl];
  g = comp_env * most > COMP_TARGET ? COMP_TARGET / comp_env : most;
  if (g < 1.0f)
    g = 1.0f;                   /* never quieter than it came */
  return a * g;
}

int txcomp_level(void)
{
  return comp_lvl;
}
