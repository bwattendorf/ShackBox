#!/bin/sh
# Host test of the hook's start decision and its way into deep standby
# (decide.h): sh hook/test.sh
set -e
cd "$(dirname "$0")"
OUT=${TMPDIR:-/tmp}/hook_test_decide.$$
gcc -std=c99 -Wall -Wextra -Werror -O1 -I. test_decide.c -o "$OUT"
"$OUT"
rm -f "$OUT"
