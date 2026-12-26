/* The on-radio DVRef refresh settings decode (app/dvref_cfg.h): the master
 * switch ON only for its sentinel (so OFF by default and on a damaged
 * byte), and the enabled-list bits with the high bits dropped. The plan
 * and the fetch are in crates/dvdir refresh.rs and the firmware; this
 * only checks the four bytes read the way they are written. */
#include <stdio.h>
#include "host.h"
#include "../app/dvref_cfg.h"

int main(void)
{
    /* the master: ON only for DVREF_AUTO_ON; every other value OFF */
    CHECK_EQ(dvref_auto_of(0), 0);              /* the default */
    CHECK_EQ(dvref_auto_of(1), 0);
    CHECK_EQ(dvref_auto_of(0xFF), 0);           /* a damaged/erased byte */
    CHECK_EQ(dvref_auto_of(DVREF_AUTO_ON), 1);
    for (int v = 0; v < 256; v++)
        CHECK_EQ(dvref_auto_of(v), v == DVREF_AUTO_ON);
    CHECK(DVREF_AUTO_ON != 0);                  /* a zeroed byte must read OFF */

    /* the list bits: only the five low bits count (YSF..NXDN) */
    CHECK_EQ(dvref_mask_of(0), 0u);
    CHECK_EQ(dvref_mask_of(0x1F), 0x1Fu);       /* all five */
    CHECK_EQ(dvref_mask_of(0xFF), 0x1Fu);       /* high bits dropped */
    CHECK_EQ(dvref_mask_of(0x01), 0x01u);       /* YSF only */
    CHECK_EQ(dvref_mask_of(0x12), 0x12u);       /* DMR + P25 */
    CHECK_EQ(DVREF_LIST_MASK, 0x1Fu);

    return check_done("test_dvref_cfg");
}
