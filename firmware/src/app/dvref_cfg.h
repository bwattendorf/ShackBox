/* The on-radio DVRef refresh's settings, in job 05's four bytes (pad_j05,
 * settings 988..991; docs/SETTINGS_MAP.md). Header only: pure integer
 * decode, no RTOS, so the host test and the firmware read the bytes the
 * same way. The fetch itself (the Wi-Fi HTTPS pull, the DVRef one-per-six-
 * hours plan in crates/dvdir refresh.rs, and rebuilding DVDIR.BIN) is the
 * laptop/radio step: see docs/cloud/rc1-05-pskrep-lists.md.
 *
 * A new outbound service ships OFF (docs/SERVICES.md): the master byte is
 * ON only for one sentinel, so 0 (the default and every older file), any
 * other value and a damaged byte all read OFF. DVRef's data is CC BY 4.0
 * and credited; only the operator's call and contact, as they typed them,
 * are ever sent, and only to DVRef. */
#ifndef DVREF_CFG_H
#define DVREF_CFG_H

#include <stdint.h>

/* settings.pad_j05[0] (byte 988): DVRef auto-refresh master. ON only for
 * this value; 0 (default/older/reset) and anything else is OFF. */
#define DVREF_AUTO_ON 0xB4

/* settings.pad_j05[1] (byte 989): which DVRef lists to refresh, a bit per
 * dvdir::refresh::List (bit 0 YSF, 1 DMR, 2 M17, 3 P25, 4 NXDN). Bits
 * above the five lists are ignored. 0 means "none" (safe: nothing is
 * fetched even when the master is ON). */
#define DVREF_LIST_BITS 5
#define DVREF_LIST_MASK ((1u << DVREF_LIST_BITS) - 1u)

/* pad_j05[2..3] (990..991): reserved, 0. */

/* the master switch: 1 ON, 0 OFF */
static inline int dvref_auto_of(int saved)
{
    return (saved & 0xFF) == DVREF_AUTO_ON;
}

/* the enabled-list bits, high bits dropped */
static inline unsigned dvref_mask_of(int saved_mask)
{
    return (unsigned)saved_mask & DVREF_LIST_MASK;
}

#endif
