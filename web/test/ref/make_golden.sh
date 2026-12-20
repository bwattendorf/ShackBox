#!/bin/sh
# Make web/test/theme_golden.txt from the firmware's own readers (.THM, JSONC, PACK.TXT; Linux or
# WSL, gcc). Run from the repository's top folder when the firmware's
# theme_set.c or json.c change, then run node web/test/theme.test.js.
# CORPUS=file uses a corpus made elsewhere (node web/test/theme_corpus.js
# file), for a WSL without node.
set -e
out=$(mktemp -d)
# the firmware host tests' flags (firmware/src/Makefile TEST_CFLAGS): lib.c's
# memset/memcpy/... in place of the C library's
gcc -O1 -Wall -fno-builtin -fno-tree-loop-distribute-patterns \
    -Dmemset=lib_memset -Dmemcpy=lib_memcpy -Dmemmove=lib_memmove \
    -Dmemcmp=lib_memcmp -Dstrlen=lib_strlen \
    -Ifirmware/src/lib -Ifirmware/src/ui -Ifirmware/src/include -Ifirmware/src/fs \
    web/test/ref/thm_ref.c firmware/src/fs/pack.c \
    firmware/src/lib/json.c firmware/src/lib/lib.c -o "$out/thm_ref"
corpus=${CORPUS:-$out/corpus.bin}
[ -n "$CORPUS" ] || node web/test/theme_corpus.js "$corpus"
"$out/thm_ref" "$corpus" > web/test/theme_golden.txt
rm -rf "$out"
wc -l web/test/theme_golden.txt
