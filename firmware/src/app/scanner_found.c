/* SCAN's AUTO channels: a decoder found its mode (scanner_found.h) */
#include "scanner_found.h"
#include "dmr.h"
#include "dstar.h"
#include "nxdn.h"
#include "p25.h"
#include "radio.h"
#include "ysf.h"

#define NXDN_SACCHS 3                   /* good SACCHs: 1 in 64 passes its CRC by chance */

uint32_t scanner_found_count(int mode)
{
    switch (mode) {
    case RADIO_P25:
        return p25_stats.units;
    case RADIO_DMR:
        return dmr_stats.bursts;        /* its syncs count locks: 1 while locked */
    case RADIO_NXDN48:
    case RADIO_NXDN96:
        return nxdn_stats.sacchs;
    case RADIO_YSF:
        return ysf_stats.fichs;
    case RADIO_DV:
        return dstar_stats.calls;
    default:
        return 0;
    }
}

int scanner_found(int mode, uint32_t from)
{
    uint32_t now = scanner_found_count(mode);
    /* DMR's bursts are its demodulator's, from 0 again at each rx_start():
     * a count below @from (taken before the decoder started again) is
     * from 0, not a move */
    uint32_t moved = now >= from ? now - from : now;

    if (mode == RADIO_NXDN48 || mode == RADIO_NXDN96)
        return moved >= NXDN_SACCHS;
    return moved != 0;
}
