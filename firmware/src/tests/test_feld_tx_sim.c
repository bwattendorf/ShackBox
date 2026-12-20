/* test_feld_tx on its own stand-in for the library's Feld Hell, always
 * (src/Makefile TEST_SRC_feld_tx_sim): the build without the library's PC
 * build is the one that did not compile (2026-12-19, FELD_TX_LIB_PEAK) */
#define FELD_FAKE_LIB
#include "test_feld_tx.c"
