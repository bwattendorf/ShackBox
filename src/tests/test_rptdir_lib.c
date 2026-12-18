/* test_rptdir_sim's checks on shackbox-modes' own repeater directory,
 * its PC build (src/Makefile TEST_SRC_rptdir_lib, as test_acars_rx), so
 * the simulator's stand-in and the library read REPEATER.CSV alike;
 * without that build it runs on the stand-in again and says so. */
#define RPTDIR_TEST_NAME "test_rptdir_lib"
#include "test_rptdir_sim.c"
