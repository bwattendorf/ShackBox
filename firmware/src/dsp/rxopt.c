/* ShackBox's receive options: the 5D word (rxopt.h) to the receive
   machines' settings. */

#include "rx.h"
#include "rxopt.h"
#include "mon.h"
#include "rxf.h"
#include "tpf.h"

void rxopt_word(int w)
{
  int kk = (w >> 16) & 0xFF, v = w & 0xFFFF;

  if (kk == RXOPT_DEEMPH)
    wfm_deemph(v & 1);
  else if (kk == RXOPT_TPF)
    tpf_word(v);
  else if (kk == RXOPT_MON)
    mon_word(v);
  else if (kk == RXOPT_NOTCH)
    rxf_notch_word(v);
  else if (kk == RXOPT_PEAK)
    rxf_peak_word(v);
  else if (kk == RXOPT_TONE)
    rxf_tone_word(v);
}
