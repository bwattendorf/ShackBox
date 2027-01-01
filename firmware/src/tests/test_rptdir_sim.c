/* The repeater directory's search on a made-up REPEATER.CSV in the
 * documented format (shackbox-modes docs/REPEATERS.md), cut into lines as
 * the card reader does (rptdir_lines_feed, a few bytes at a time) and fed
 * to the directory: the simulator's stand-in (sim/fake_rptdir.c) here,
 * the library's own PC build in test_rptdir_lib (the same checks, which
 * keep the two reading the file alike). Made-up repeaters, calls and
 * positions only. */
#include <stdio.h>
#include "host.h"
#include "lib.h"
#include "../app/rptdir.c"

#ifndef RPTDIR_TEST_NAME
#define RPTDIR_TEST_NAME "test_rptdir_sim"
#endif

static const char csv[] =
    "Output,Offset,Tone,Mode,Lat,Lon,Call,Name\r\n"
    "146.940,-0.600,100.0,FM,45.0500,-75.0100,K1ABC,Hill\r\n"
    "442.100,+5.000,,DMR,45.1000,-74.9000,K1ABC,Town\r\n"
    "145.250,-0.600,,D-STAR,45.0200,-75.0500,N0RPT,Club\r\n";

static void one_line(const char *s, int n)
{
    sbx_rptdir_line(s, n);
}

/* the file searched from 45 N 75 W: how many kept */
static int search(uint32_t km, uint32_t bands, const char *text, int piece)
{
    struct rptdir_lines l;
    int n = (int)strlen(text);

    CHECK_EQ(sbx_rptdir_begin(450000000, -750000000, km, bands, 0, -1, RPTDIR_CONE), 0);
    rptdir_lines_init(&l);
    for (int at = 0; at < n; at += piece)
        rptdir_lines_feed(&l, text + at, n - at < piece ? n - at : piece, one_line);
    rptdir_lines_end(&l, one_line);
    return sbx_rptdir_count();
}

int main(void)
{
    struct sbx_rpt r[3];
    int lines = -1, errors = -1;

    /* all three within 50 km, every line understood, nearest first */
    CHECK_EQ(search(50, 0, csv, 7), 3);
    sbx_rptdir_stats(&lines, &errors);
    CHECK_EQ(lines, 4);
    CHECK_EQ(errors, 0);
    for (int i = 0; i < 3; i++)
        CHECK_EQ(sbx_rptdir_get(i, &r[i]), 0);
    CHECK_EQ(sbx_rptdir_get(3, &r[0]) == 0, 0);
    CHECK(r[0].dist_m <= r[1].dist_m && r[1].dist_m <= r[2].dist_m);
    CHECK_EQ(r[0].out_khz, 145250);
    CHECK_STR(r[0].call, "N0RPT");
    CHECK_EQ(r[0].mode, SBX_RPT_DV);
    CHECK_EQ(r[1].out_khz, 146940);
    CHECK_EQ(r[1].offset_khz, -600);
    CHECK_EQ(r[1].tone_dhz, 1000);
    CHECK_STR(r[1].name, "Hill");
    CHECK_EQ(r[2].out_khz, 442100);
    CHECK_EQ(r[2].offset_khz, 5000);
    CHECK_EQ(r[2].mode, SBX_RPT_DMR);
    /* 0.02 degree north, 0.05 west at 45 N: about 2224 m and 3931 m, 4516 m */
    CHECK(r[0].dist_m > 4450 && r[0].dist_m < 4580);
    CHECK(r[0].bearing > 270 && r[0].bearing < 315);

    /* the band and the distance filter; the file read whole at once too */
    CHECK_EQ(search(50, SBX_RPT_BAND_2M, csv, 1), 2);
    CHECK_EQ(search(50, SBX_RPT_BAND_70CM, csv, 512), 1);
    CHECK_EQ(search(5, 0, csv, 512), 1);
    CHECK_EQ(search(0, 0, csv, 512), 3);
    CHECK_EQ(search(50, SBX_RPT_BAND_6M, csv, 512), 0);
    sbx_rptdir_stats(&lines, &errors);
    CHECK_EQ(lines, 4);
    CHECK_EQ(errors, 0);

    /* a line that gives half a position: counted as not read, the rest
     * kept (one that gives none is read since #263: below) */
    CHECK_EQ(search(50, 0, "# mine\nFrequency,Lat,Lon,Call\n146.520,,-75.0,K1ABC\n147.000,45.01,-75.0,N0RPT\n", 5), 1);
    sbx_rptdir_stats(&lines, &errors);
    CHECK_EQ(errors, 1);
#ifdef RPTDIR_NO_LIB
    printf("%s: no PC build of shackbox-modes (SBX_MODES_HOST_LIB): run on the stand-in\n", RPTDIR_TEST_NAME);
#endif
    /* one without a position (as the radio's own SAVE TO REPEATERS may
     * leave it): understood, after all the others, whatever the distance */
    CHECK_EQ(search(5, 0, "Output,Lat,Lon,Name\n146.700,,,No place\n145.250,45.0100,-75.0000,Near\n"
                          "146.940,46.5000,-75.0000,Far\n146.820,45.0000,,Half\n", 9), 2);
    sbx_rptdir_stats(&lines, &errors);
    CHECK_EQ(errors, 1);                        /* half a position is a mistake */
    CHECK_EQ(sbx_rptdir_get(0, &r[0]), 0);
    CHECK_STR(r[0].name, "Near");
    CHECK_EQ(sbx_rptdir_get(1, &r[1]), 0);
    CHECK_STR(r[1].name, "No place");
    CHECK_EQ(r[1].dist_m, SBX_RPT_NO_DIST);
    return check_done(RPTDIR_TEST_NAME);
}
