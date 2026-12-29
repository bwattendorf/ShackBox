#!/bin/sh
# Sign the online-update manifest that tools/site_update.py laid out, in one
# command, on Bruce's own PC (docs/RELEASE_CHECKLIST.md "Online update").
#
#   sh tools/sign_update.sh VERSION [CHANNEL]
#
# VERSION must be the version written in site/update/CHANNEL/MANIFEST.TXT
# (CHANNEL is beta unless given): typing it is the operator's "yes, sign
# this one". The script
#   1. checks the manifest is unsigned, for that version and channel,
#   2. prints what is about to be signed (seq, version, every file),
#   3. builds tools/shackbox-sign if needed,
#   4. signs with the secret key file (read only by shackbox-sign; this
#      script never prints, copies or moves it),
#   5. verifies the result exactly as the radio will, with the public key
#      that is built into the firmware, and with every file's size and
#      SHA-256.
# It stops at the first problem and leaves the unsigned manifest as it was.
#
# SBX_SIGN: a shackbox-sign program to use instead of building one.
# The key files: SBX_KEY and SBX_PUB, or by default ShackBoxKey\ in the
# Windows user's folder (shackbox-release.secret / .pub). The secret must
# be outside this repository; the script refuses otherwise.
#
# From Git Bash on Windows it runs itself again inside WSL (where cargo is).
set -eu

if [ "$(uname -s | cut -c1-5)" = "MINGW" ] || [ "$(uname -s | cut -c1-4)" = "MSYS" ]; then
    here=$(cd "$(dirname "$0")/.." && pwd -W | sed 's#\\#/#g')
    drive=$(printf '%s' "$here" | cut -c1 | tr 'A-Z' 'a-z')
    wsl_repo="/mnt/$drive$(printf '%s' "$here" | cut -c3-)"
    exec env MSYS_NO_PATHCONV=1 wsl -e sh "$wsl_repo/tools/sign_update.sh" "$@"
fi

export PATH="$HOME/.cargo/bin:$PATH"

die() { echo "sign_update: $*" >&2; exit 1; }

[ $# -ge 1 ] || die "usage: sh tools/sign_update.sh VERSION [beta|release|test]"
want_version=$1
channel=${2:-beta}
word=$channel                           # the manifest's own word; the beta builds (test) are of channel beta
case $channel in beta|release) ;; test) word=beta ;; *) die "channel must be beta, release or test" ;; esac

repo=$(cd "$(dirname "$0")/.." && pwd)
dir="$repo/site/update/$channel"
man="$dir/MANIFEST.TXT"
[ -f "$man" ] || die "no $man: run tools/site_update.py first"

if [ -z "${SBX_KEY:-}" ] || [ -z "${SBX_PUB:-}" ]; then
    prof=$(cmd.exe /c 'echo %USERPROFILE%' 2>/dev/null | tr -d '\r') || prof=""
    [ -n "$prof" ] || die "set SBX_KEY and SBX_PUB (no Windows user folder found)"
    prof=$(wslpath "$prof")
    SBX_KEY=${SBX_KEY:-$prof/ShackBoxKey/shackbox-release.secret}
    SBX_PUB=${SBX_PUB:-$prof/ShackBoxKey/shackbox-release.pub}
fi
[ -f "$SBX_KEY" ] || die "secret key file not found (SBX_KEY)"
[ -f "$SBX_PUB" ] || die "public key file not found (SBX_PUB)"
key_dir=$(cd "$(dirname "$SBX_KEY")" && pwd)
case "$key_dir/" in "$repo"/*) die "the secret key file is inside the repository: move it out" ;; esac

# The public key must be one the firmware trusts.
pub_hex=$(sed -n 2p "$SBX_PUB" | tr -d ' \r\n')
printf '%s' "$pub_hex" | grep -Eq '^[0-9a-f]{64}$' || die "public key file is not a shackbox-sign public key"
fw_hex=$(sed -n 's/.*{\(.*\)}.*/\1/p;/0x/p' "$repo/firmware/src/app/update_keys.h" |
    grep -o '0x[0-9a-f][0-9a-f]' | sed 's/0x//' | tr -d '\n')
case $fw_hex in *"$pub_hex"*) ;; *) die "this public key is not built into the firmware (firmware/src/app/update_keys.h)" ;; esac

# The manifest: unsigned, the version typed, the channel asked.
grep -q '^sig ' "$man" && die "the manifest is already signed"
[ "$(sed -n 1p "$man")" = "SBXUPD 1" ] || die "not a ShackBox manifest"
got_version=$(sed -n 's/^version //p' "$man")
got_channel=$(sed -n 's/^channel //p' "$man")
[ "$got_version" = "$want_version" ] || die "the manifest is for version '$got_version', not '$want_version'"
[ "$got_channel" = "$word" ] || die "the manifest is for channel '$got_channel', not '$word'"

echo "About to sign site/update/$channel/MANIFEST.TXT:"
grep -E '^(seq|version|channel|min-seq|notes) ' "$man" | sed 's/^/  /'
grep '^file ' "$man" | awk '{printf "  %-28s %9s bytes  %s...\n", $2, $3, substr($4,1,12)}'

target=${CARGO_TARGET_DIR:-$HOME/.cache/shackbox-sign-target}
tool=${SBX_SIGN:-$target/release/shackbox-sign}
if [ -z "${SBX_SIGN:-}" ] && { [ ! -x "$tool" ] || [ -n "$(find "$repo/tools/shackbox-sign" -newer "$tool" -type f 2>/dev/null | head -1)" ]; }; then
    echo "Building shackbox-sign ..."
    (cd "$repo" && CARGO_TARGET_DIR="$target" cargo build -q --release -p shackbox-sign) ||
        die "could not build shackbox-sign"
fi

tmp="$man.signing"
cp "$man" "$tmp"
if ! "$tool" sign --key "$SBX_KEY" "$tmp" >/dev/null; then
    rm -f "$tmp"; die "signing failed; the manifest is unchanged"
fi
if ! "$tool" verify --pub "$SBX_PUB" --dir "$dir" "$tmp"; then
    rm -f "$tmp"; die "the signed manifest did not verify; the manifest is unchanged"
fi
mv "$tmp" "$man"
echo "Signed and verified: site/update/$channel/MANIFEST.TXT ($got_version)."
echo "Next: commit site/update/$channel/ and merge, then SET > Online Update > CHECK on a radio."
