/* Which kind each audio codec is: the FLAG pin read at the start and an
   I2C probe of both addresses, put together (codec_pick.c). board.c runs
   it on the SHARC; the ARM decodes the result from the DSP's DB000025
   answer (drivers/codec_info.c); src/tests/test_codec_detect.c tests both.
   Plain C89 with no headers: it is built by the SHARC's compiler and by
   the ARM's and host's gcc.

   A codec is either an AKM AK4951 at I2C address 0x12 or a
   TLV320AIC310x-like codec at 0x18 (board.c). The pin decides, as the
   stock program and upstream's Open705 (va3bpf/Open705 92e8208, from
   pcpackrat's patch in issue #59) do; the probe only reports, per codec:
     - the probe answers at one address only, the pin's kind: no flag;
       the other kind: CP_DISAGREE (logged as a warning; ShackBox until
       2026-12-18 followed the probe here);
     - no answer at either address: CP_NONE;
     - an answer at both: CP_BOTH (two devices on one routed bus should
       not happen). */

#ifndef CODEC_PICK_H
#define CODEC_PICK_H

/* codec_pick()'s result, a codec's 7 bits */
#define CP_PIN      0x01        /* the FLAG pin read high: an AK4951 by the pin */
#define CP_ACK12    0x02        /* 0x12 (AK4951) acknowledged */
#define CP_ACK18    0x04        /* 0x18 (the AIC-like codec) acknowledged */
#define CP_DISAGREE 0x08        /* the probe found the kind the pin did not */
#define CP_NONE     0x10        /* neither address answered */
#define CP_BOTH     0x20        /* both addresses answered */
#define CP_DETAIL   0x3F        /* the bits above */
#define CP_AK       0x40        /* the choice, the pin's: an AK4951 (else the 0x18 codec) */

/* The DSP's DB000025 answer (status.c), less its 0x10000:
     bit 0       the USB codec (IC301) is set up as an AK4951
     bit 1       the speaker codec (IC251) is set up as an AK4951
     bit 2       the I2C probe ran (0 from a program before it: bits 0, 1
                 are then the pins alone)
     bits 9..4   the USB codec's CP_PIN .. CP_BOTH
     bits 15..10 the speaker codec's CP_PIN .. CP_BOTH */
#define CS_USB      0           /* @which: the USB codec */
#define CS_SPK      1           /* the speaker codec */
#define CS_PROBED   0x04
#define CS_SHIFT(which) ((which) ? 10 : 4)

/* A codec's bits from its pin (nonzero: read high) and whether 0x12 and
   0x18 acknowledged the probe */
int codec_pick(int pin_ak, int ack12, int ack18);
/* @word with codec @which's bits replaced by @pick's (codec_pick()), and
   CS_PROBED */
int codec_status(int word, int which, int pick);

#endif
