/* ShackBox's receive options: the 5D word (rxopt.h) to the receive
   machines' settings. */

#include "rx.h"
#include "rxopt.h"

void rxopt_word(int w)
{
  int kk = (w >> 16) & 0xFF, v = w & 0xFFFF;

  if (kk == RXOPT_DEEMPH)
    wfm_deemph(v & 1);
}
