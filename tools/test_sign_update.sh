#!/bin/sh
# Tests tools/sign_update.sh with a throwaway key on a made-up release in a
# temporary folder (never the real key, never site/update/). Run in WSL or
# Linux: sh tools/test_sign_update.sh
set -u
export PATH="$HOME/.cargo/bin:$PATH"
R=$(cd "$(dirname "$0")/.." && pwd)
T=$(mktemp -d); trap 'rm -rf "$T"' EXIT
mkdir -p "$T/repo/firmware/src/app" "$T/keys"
cp -r "$R/tools" "$T/repo/"
export CARGO_TARGET_DIR=${CARGO_TARGET_DIR:-$HOME/.cache/shackbox-sign-target}
(cd "$R" && cargo build -q --release -p shackbox-sign) || { echo "FAIL: build"; exit 1; }
S=$CARGO_TARGET_DIR/release/shackbox-sign
export SBX_SIGN=$S
$S keygen --out "$T/keys/t.secret" --pub "$T/keys/t.pub" >/dev/null
$S keygen --out "$T/keys/o.secret" --pub "$T/keys/o.pub" >/dev/null
{ echo 'static const unsigned char k[1][32] = {{'; sed -n 2p "$T/keys/t.pub" | sed 's/../0x&, /g'; echo '}};'; } \
    > "$T/repo/firmware/src/app/update_keys.h"
D=$T/repo/site/update/beta; mkdir -p "$D/IC-705"; head -c 1000 /dev/urandom > "$D/IC-705/APP.BIN"
$S manifest --dir "$D" --seq 3 --version 0.6.0-beta.3 --channel beta --model IC-705 --min-seq 1 --notes t --out "$D/MANIFEST.TXT" >/dev/null
cp "$D/MANIFEST.TXT" "$T/unsigned"
export SBX_KEY=$T/keys/t.secret SBX_PUB=$T/keys/t.pub
pass=0 fail=0
check() { if [ "$1" = 0 ]; then pass=$((pass+1)); else fail=$((fail+1)); echo "FAIL: $2"; fi; }
refuses() { # name, expected text, args...
    name=$1 text=$2; shift 2
    out=$(sh "$T/repo/tools/sign_update.sh" "$@" 2>&1); rc=$?
    [ $rc -ne 0 ]; check $? "$name: exit $rc"
    printf '%s' "$out" | grep -q "$text"; check $? "$name: no '$text' in: $out"
    cmp -s "$D/MANIFEST.TXT" "$T/unsigned"; check $? "$name: manifest changed"
}
refuses "wrong version" "not '0.6.0-beta.9'" 0.6.0-beta.9
refuses "wrong channel" "release/MANIFEST.TXT" 0.6.0-beta.3 release
cp "$D/IC-705/APP.BIN" "$T/app"; echo x >> "$D/IC-705/APP.BIN"
refuses "file changed after layout" "did not verify" 0.6.0-beta.3
cp "$T/app" "$D/IC-705/APP.BIN"
SBX_KEY=$T/keys/o.secret SBX_PUB=$T/keys/o.pub refuses "key not in firmware" "not built into the firmware" 0.6.0-beta.3
cp "$T/keys/t.secret" "$T/repo/k.secret"
SBX_KEY=$T/repo/k.secret refuses "secret inside repo" "inside the repository" 0.6.0-beta.3
rm "$T/repo/k.secret"
out=$(sh "$T/repo/tools/sign_update.sh" 0.6.0-beta.3 2>&1); check $? "good: $out"
[ "$(grep -c '^sig ' "$D/MANIFEST.TXT")" = 1 ]; check $? "good: one sig line"
$S verify --pub "$T/keys/t.pub" --dir "$D" "$D/MANIFEST.TXT" >/dev/null; check $? "good: verifies"
printf '%s' "$out" | grep -q "$(sed -n 2p "$T/keys/t.secret" 2>/dev/null | cut -c1-16)X" ; [ $? -ne 0 ]; check $? "good: secret not printed"
out=$(sh "$T/repo/tools/sign_update.sh" 0.6.0-beta.3 2>&1); [ $? -ne 0 ] && printf '%s' "$out" | grep -q "already signed"; check $? "signs only once"
# the beta builds' folder: the manifest's word is beta
mkdir -p "$T/repo/site/update/test"; cp -r "$D/IC-705" "$T/repo/site/update/test/"; cp "$T/unsigned" "$T/repo/site/update/test/MANIFEST.TXT"
out=$(sh "$T/repo/tools/sign_update.sh" 0.6.0-beta.3 test 2>&1); check $? "test folder: $out"
$S verify --pub "$T/keys/t.pub" --dir "$T/repo/site/update/test" "$T/repo/site/update/test/MANIFEST.TXT" >/dev/null; check $? "test folder: verifies"
echo "test_sign_update: $pass passed, $fail failed"
[ $fail = 0 ]
