/* The DSP's DB000025 answer in words (codec_info.h). */
#include "codec_info.h"
#include "lib.h"
#include "../dsp/codec_pick.h"

int codec_info_is_answer(uint32_t w)
{
    return (w & 0xFFFF0000u) == 0x00010000u;
}

static const char *kind(int ak)
{
    return ak ? "AK4951 at 0x12" : "TLV320AIC310x-like codec at 0x18";
}

int codec_info_text(uint32_t w, int which, char *out, int max)
{
    const char *name = which ? "speaker (IC251)" : "USB (IC301)";
    int ak = (w >> which & 1) != 0;
    int d = (int)(w >> CS_SHIFT(which)) & CP_DETAIL;

    if (!(w & CS_PROBED)) {
        format(out, max, "codec %s: %s (by the pin only: this SHARC program has no I2C probe)",
               name, kind(ak));
        return 0;
    }
    if (d & CP_DISAGREE) {
        format(out, max, "codec %s: %s by the pin; the I2C probe found %s (pin and probe disagree)",
               name, kind(ak), kind(!ak));
        return 1;
    }
    if (d & CP_NONE) {
        format(out, max, "codec %s: no I2C answer at 0x12 or 0x18; %s by the pin", name, kind(ak));
        return 1;
    }
    if (d & CP_BOTH) {
        format(out, max, "codec %s: I2C answers at both 0x12 and 0x18; %s by the pin", name, kind(ak));
        return 1;
    }
    format(out, max, "codec %s: %s (pin and I2C probe agree)", name, kind(ak));
    return 0;
}
