/* A stand-in for shackbox-modes' repeater directory (shackbox_rptdir.h),
 * for the simulator (sim.mk takes every .c file in sim/). */
#include <stdint.h>
#include "shackbox_rptdir.h"

/* ---- the repeater directory (shackbox_rptdir.h): the lines counted, none
 * kept (the simulator has no card; docs/RPTDIR.md) */
static int rd_lines;

int sbx_rptdir_begin(int32_t lat_e7, int32_t lon_e7, uint32_t max_km, uint32_t band_mask, uint32_t mode_mask,
                     int course_deg, int cone_deg)
{
    (void)lat_e7, (void)lon_e7, (void)max_km, (void)band_mask, (void)mode_mask, (void)course_deg, (void)cone_deg;
    rd_lines = 0;
    return 0;
}

void sbx_rptdir_line(const char *line, int n)
{
    (void)line, (void)n;
    rd_lines++;
}

int sbx_rptdir_count(void)
{
    return 0;
}

int sbx_rptdir_get(int i, struct sbx_rpt *out)
{
    (void)i, (void)out;
    return -1;
}

void sbx_rptdir_stats(int *lines, int *errors)
{
    *lines = rd_lines;
    *errors = 0;
}
