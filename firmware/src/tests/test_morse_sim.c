/* test_morse on the simulator's stand-in (sim/fake_morse.c), always (src/
 * Makefile TEST_SRC_morse_sim): the build without the library's PC build
 * (no SBX_MODES_HOST_LIB, or one without the Morse trainer) is the one
 * that did not compile (2026-12-19, the 64-bit size_t against lib.h) */
#undef MORSE_REAL_LIB
#include "test_morse.c"
