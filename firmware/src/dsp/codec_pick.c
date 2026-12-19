/* The codec kind from the pin and the I2C probe (codec_pick.h). */

#include "codec_pick.h"

int codec_pick(int pin_ak, int ack12, int ack18)
{
  int r = (pin_ak ? CP_PIN : 0) | (ack12 ? CP_ACK12 : 0) | (ack18 ? CP_ACK18 : 0);
  int ak = pin_ak != 0;

  if (ack12 && ack18)
    r |= CP_BOTH;
  else if (!ack12 && !ack18)
    r |= CP_NONE;
  else if ((ack12 != 0) != ak)
    r |= CP_DISAGREE;           /* the probe found the other kind: the pin
                                   still decides (upstream's rule, 92e8208) */
  return r | (ak ? CP_AK : 0);
}

int codec_status(int word, int which, int pick)
{
  int bit = 1 << which;
  int sh = CS_SHIFT(which);

  word &= ~(bit | CP_DETAIL << sh);
  return word | (pick & CP_AK ? bit : 0) | (pick & CP_DETAIL) << sh | CS_PROBED;
}
