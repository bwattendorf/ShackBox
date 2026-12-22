/* The scanner's AUTO search (SCAN > SCANNER, app/scanner_ui.c) tries the
 * digital decoders in turn and keeps the one that is "found". Found must
 * mean a real decode, not a raw frame-sync match: the D-STAR and DMR
 * bit-sync words (24 and 48 bits, matched with a few bit errors) turn up in
 * FM voice and in noise, so dstar_stats.syncs / dmr_stats.syncs rise on an
 * analog station and the search would stick on "AUTO DV" (or DMR) on an FM
 * channel such as NOAA 162.550. So this counts only frames, data units or
 * voice/control bursts that passed the decoder's own error checks, which FM
 * voice and noise cannot raise. See docs/SCANNER.md.
 *
 * Receive only: this reads the decoders' counters; it never keys or tunes. */
#include "scanner_found.h"
#include "dmr.h"
#include "dstar.h"
#include "nxdn.h"
#include "p25.h"
#include "radio.h"
#include "ysf.h"

uint32_t scanner_found_count(int mode)
{
    switch (mode) {
    case RADIO_P25:
        /* whole data units, each with an NID and a decoded NAC */
        return p25_stats.units;
    case RADIO_DMR:
        /* voice bursts and BPTC+CRC-checked LC headers, not the raw sync */
        return dmr_stats.voice + dmr_stats.headers;
    case RADIO_NXDN48:
    case RADIO_NXDN96:
        /* AMBE voice frames and FACCHs (CRC-12), not the frame hunt or the
         * lone SACCH (CRC-6 is short enough to pass on noise once in a while) */
        return nxdn_stats.voice + nxdn_stats.facchs;
    case RADIO_YSF:
        /* FICHs that passed Golay + CRC */
        return ysf_stats.fichs;
    case RADIO_DV:
        /* AMBE voice frames and radio headers whose FCS was right, not the
         * raw 24-bit bit-sync (dstar_stats.syncs) */
        return dstar_stats.voice + (dstar_stats.headers - dstar_stats.headers_bad);
    default:
        return 0;
    }
}
