/* The transmit monitor: see mon.h. */

#include "rx.h"
#include "mon.h"

int mon_on;
static float level = 0.5f;      /* stock's default, 50 % */

void mon_word(int v)
{
  int l = v & 0xFF;

  mon_on = (v >> 15) & 1;
  level = (float)(l > 100 ? 100 : l) / 100.0f;
}

float mon_frame(float src, int transmitting, int phones, int mode, int loopback)
{
  if (!mon_on || !transmitting || !phones || loopback || mode == RX_CW || mode == RX_CWR)
    return 0.0f;
  return level * src;
}
