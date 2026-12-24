/* VOX's levels: see voxlvl.h */
#include "fmath.h"
#include "voxlvl.h"

/* 1/e in VOX_LVL_SPK_FALL_S at 48 kHz: 1 - 1/(0.3 x 48000) */
#define SPK_FALL (1.0f - 1.0f / (VOX_LVL_SPK_FALL_S * 48000.0f))

static int vl_on;               /* the 5B word's: 0 at every start */
static int vl_polls;            /* status polls while on */
static float vl_mic;            /* the microphone's peak since the last answer */
static float vl_env;            /* the speaker's follower */
static float vl_spk;            /* its most since the last answer */

void vox_lvl_word(int w)
{
  int e = w & 1;

  if (e && !vl_on) {
    vl_polls = 0;
    vl_mic = vl_env = vl_spk = 0.0f;
  }
  vl_on = e;
}

int vox_lvl_on(void)
{
  return vl_on;
}

void vox_lvl_frame(float mic, float spk)
{
  if (!vl_on)
    return;
  if (mic < 0.0f)
    mic = -mic;
  if (spk < 0.0f)
    spk = -spk;
  if (mic > vl_mic)
    vl_mic = mic;
  vl_env *= SPK_FALL;
  if (spk > vl_env)
    vl_env = spk;
  if (vl_env > vl_spk)
    vl_spk = vl_env;
}

/* 255 + 2 x 20 log10(x) = 255 + 12.0412 log2(x) */
int vox_lvl_of(float x)
{
  float v;

  if (x >= 1.0f)
    return 255;
  if (x < 1e-7f)
    return 0;
  v = 255.0f + 12.041200f * log2f_(x);
  if (v <= 0.0f)
    return 0;
  if (v >= 255.0f)
    return 255;
  return (int)(v + 0.5f);
}

int vox_lvl_poll(int *w)
{
  if (!vl_on)
    return 0;
  if (vl_polls++ % VOX_LVL_EVERY != 0)
    return 0;
  *w = VOX_LVL_TAG | vox_lvl_of(vl_mic) << 8 | vox_lvl_of(vl_spk);
  vl_mic = 0.0f;
  vl_spk = vl_env;
  return 1;
}
