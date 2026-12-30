#!/usr/bin/env python3
"""Build everything Open705 puts on the SD card, compilers included.

    python3 build.py [--test] [--system-gcc] [--distro NAME]
    python3 build.py --sim

Fetches what it needs the first time. The compilers go into
~/.cache/open705, once per machine, for every copy of the repository:

  - the ARM compiler: Arm's GNU Arm Embedded Toolchain 9-2020-q2-update,
    the version the radio is tested with, checked by its SHA-256 (one of
    that version on the PATH is used instead);
  - the SHARC compiler, github.com/va3bpf/sharc-toolchain, cloned at a
    fixed commit and built (tools/sharc/build_dsp.py).

FreeRTOS and LVGL go into src/third_party/ (src/Makefile fetches them).

Then builds BOOT.BIN and APP.BIN (src/Makefile) and DSPPROG.BIN, and puts
them in build/card/IC-705/, ready to copy to the card, with the world
map page's WORLD.MAP (card/, committed). With an official
package in firmware/ (705E140.dat, see docs/install.md) it also makes
FPGA.BIN and the patched package 705SDB40.dat (build/card/IC-705/, where stock's Firmware Update looks).

Runs on Linux (x86-64 or aarch64) with git, make, gcc with 32-bit
support, g++, curl or wget and python3; on Debian or Ubuntu:

    sudo apt install build-essential gcc-multilib git curl python3

On Windows it runs in WSL. It never builds on the Windows drive (slow, and
WSL's access to it can drop): it copies the repository's files to WSL's own
disk (~/open705), builds there and copies build/card/ and src/build/ back.

  --test        also run the host tests (make -C src test)
  --system-gcc  use the arm-none-eabi-gcc on the PATH instead of fetching one
  --distro      Windows: the WSL distribution (default: WSL's default)
  --sim         only the screen simulator, with the PC's gcc (make -C src
                sim; docs/SIMULATOR.md): src/build/sim/shackbox-sim, to run
                on Linux (in WSL on Windows)
"""
import argparse
import hashlib
import os
import platform
import shutil
import subprocess
import sys
import tarfile
import tempfile
import urllib.request
from pathlib import Path

REPO = Path(__file__).resolve().parent
CARD = REPO / "build" / "card" / "IC-705"

GCC_NAME = "gcc-arm-none-eabi-9-2020-q2-update"
GCC_URL = "https://developer.arm.com/-/media/Files/downloads/gnu-rm/9-2020q2/" + GCC_NAME + "-{}.tar.bz2"
GCC_SHA256 = {
    "x86_64": ("x86_64-linux", "5adc2ee03904571c2de79d5cfc0f7fe2a5c5f54f44da5b645c17ee57b217f11f"),
    "aarch64": ("aarch64-linux", "1f4165c25e2cff80e29870f409862487ba470afd436e245ba3c743108e17b8ac"),
}

# kept in the WSL copy between builds: fetched and built things
WSL_KEEP = ("src/third_party", "src/build", "build", "firmware")


def run(cmd, cwd=None, env=None):
    print("+ " + " ".join(str(c) for c in cmd), flush=True)
    r = subprocess.run([str(c) for c in cmd], cwd=cwd, env=env)
    if r.returncode:
        sys.exit(f"build: failed ({r.returncode})")


# ------------------------------------------------------------ Linux: the build

def download(url, dest):
    """url into dest, with a progress line; a .part file until it is whole."""
    print(f"+ download {url}", flush=True)
    part = dest.with_name(dest.name + ".part")
    with urllib.request.urlopen(url) as r, open(part, "wb") as f:
        total = int(r.headers.get("Content-Length") or 0)
        done = 0
        while True:
            block = r.read(1 << 20)
            if not block:
                break
            f.write(block)
            done += len(block)
            if total:
                print(f"\r  {done >> 20} of {total >> 20} MB", end="", flush=True)
    print(flush=True)
    part.rename(dest)


def arm_gcc():
    """The bin/ directory of the pinned ARM compiler: one already on the PATH
    when it is that version, else our own, fetched and unpacked once into
    ~/.cache/open705, for every copy of the repository."""
    cache = Path.home() / ".cache" / "open705"
    home = cache / GCC_NAME
    if (home / "bin" / "arm-none-eabi-gcc").exists():
        return home / "bin"
    on_path = shutil.which("arm-none-eabi-gcc")
    if on_path:
        v = subprocess.run([on_path, "--version"], capture_output=True, text=True).stdout
        if "9-2020-q2-update" in v:
            print(f"+ using {on_path} (9-2020-q2-update)", flush=True)
            return Path(on_path).parent
    machine = platform.machine()
    if machine not in GCC_SHA256:
        sys.exit(f"build: no ARM compiler download for {machine}; install arm-none-eabi-gcc "
                 "and use --system-gcc")
    arch, sha = GCC_SHA256[machine]
    cache.mkdir(parents=True, exist_ok=True)
    tar = cache / f"{GCC_NAME}-{arch}.tar.bz2"
    if not tar.exists():
        download(GCC_URL.format(arch), tar)
    h = hashlib.sha256()
    with open(tar, "rb") as f:
        for block in iter(lambda: f.read(1 << 20), b""):
            h.update(block)
    if h.hexdigest() != sha:
        tar.unlink()
        sys.exit(f"build: {tar.name}: SHA-256 {h.hexdigest()}, expected {sha}; deleted, run again")
    print(f"+ unpack {tar.name}", flush=True)
    with tarfile.open(tar) as t:
        t.extractall(cache)
    tar.unlink()
    return home / "bin"


def find_package():
    """The official package in firmware/: 705E140.dat (or another 1.40/1.41)."""
    found = sorted((REPO / "firmware").glob("705[EJ]14[01].dat"))
    return found[0] if found else None


def build_sim():
    """The screen simulator (docs/SIMULATOR.md): no ARM or SHARC compiler."""
    run(["make", "-C", REPO / "src", "-j" + str(os.cpu_count() or 1), "sim"])
    print(f"\nthe simulator: {REPO / 'src' / 'build' / 'sim' / 'shackbox-sim'}")
    print("  a tour of the screens into sim/out/: src/build/sim/shackbox-sim sim/scripts/tour.txt")


# the apps src/Makefile builds (docs/APPS.md), each with the call
# shackbox-modes' library (SBX_MODES_LIB) must have for it to link
APPS = (
    ("XARA.BIN", "sbx_xara_heap_add", "XARA's heap"),
    ("HAMCLOCK.BIN", "sbx_lookup_cache_find", "the lookup cache"),
    ("MAP.BIN", "sbx_mapfile_open2", "the street-map reader"),
    ("FREEDV.BIN", None, "FreeDV (codec2, built into the app)"),
    ("JS8.BIN", "sbx_js8_init", "the JS8 receiver"),
    ("WEFAX.BIN", "sbx_wefax_work_init", "the WEFAX receiver"),
    ("JT9.BIN", "sbx_jt9_finish", "the JT9 receiver"),
    ("CWSKIM.BIN", "sbx_skimalert_feed", "the CW skimmer's alerts"),
    ("NWRSAME.BIN", "sbx_nwr_init", "the NOAA Weather Radio SAME receiver"),
    ("ALE.BIN", "sbx_ale_work_init", "the 2G ALE receiver"),
    # ShackBox's own pages (src/apps/pages.mk)
    ("AWARDS.BIN", "sbx_awards_add_adif", "the award tracker"),
    ("LOG.BIN", "sbx_logj_read", "the one logbook browser"),
    ("LOGSEND.BIN", "sbx_tq8_p12_info", "the LoTW certificate manager"),
    ("NAVTEX.BIN", "sbx_navtex_work_init", "the NAVTEX receiver"),
    ("ACARS.BIN", "sbx_acars_init", "the ACARS receiver"),
    ("SELCAL.BIN", "sbx_selcal_init", "the SELCAL receiver"),
    ("DSC.BIN", "sbx_dsc_work_init", "the DSC receiver"),
    ("FOX.BIN", "sbx_radar_format_distance", "the radar's distances"),
    ("SAT.BIN", None, "SAT (our own SGP4, no library call)"),
    ("MORSE.BIN", "sbx_morse_work_init", "the Morse trainer"),
    ("POCSAG.BIN", "sbx_pocsag_init", "the POCSAG receiver"),
    ("AIS.BIN", "sbx_ais_init", "the AIS receiver"),
    ("DPMR.BIN", "sbx_dpmr_push", "the dPMR receiver"),
    ("CUBESAT.BIN", "sbx_bpsk1200_init", "the 1200 bps BPSK satellite telemetry receiver"),
    ("PACKET.BIN", "sbx_pktmon_init", "the packet monitor"),
    ("HELL.BIN", "sbx_hellt_rx_init", "the Hell receiver"),
    ("ARDOP.BIN", "sbx_ardop_init", "the ARDOP session"),
    ("WINLINK.BIN", "sbx_wl_config", "the Winlink session"),
    ("WLGW.BIN", "sbx_wlgw_query_begin", "the gateway list"),
    ("P25TRUNK.BIN", "sbx_p25t_init", "the P25 Phase 1 trunk follower"),
    ("WEATHER.BIN", "sbx_wx_feed_in", "the weather data's reader"),
    ("DXC.BIN", "sbx_dxc_feed", "the DX cluster parser"),
    ("MESHCORE.BIN", "sbx_mesh_work_init", "the MeshCore companion client"),
    ("WWV.BIN", "sbx_wwv_rx_start", "the WWV/WWVH time-code receiver"),
    ("OLIVIA.BIN", "sbx_olivia_rx_init", "the Olivia receiver"),
    ("PSK.BIN", None, "PSK (our own receiver, app/psk_dec.c, no library call)"),
    ("RTTY.BIN", "sbx_rtty_rx_push", "the RTTY receiver"),
    ("SSTV.BIN", "sbx_sstv_tx_read_freq", "SSTV"),
    ("PROP.BIN", "sbx_prop_estimate", "the HF propagation estimate"),
    ("ROUTE.BIN", "sbx_route_work_size", "the route planner"),
    ("MESSAGES.BIN", "sbx_ics213_build", "the radiogram and ICS-213 forms"),
    ("NETS.BIN", "sbx_net_work_init", "the net finder"),
    ("BEACONS.BIN", "sbx_ncdxf_slot", "the NCDXF/IARU beacon schedule"),
)

# built with --test so that it cannot go stale, never on the card (src/apps/template)
TEMPLATE_APPS = ("TEMPLATE.BIN",)


def app_images(env):
    """The apps src/Makefile can build with this library: each whose
    library call is there (the others are named, not built); FREEDV.BIN
    (docs/FREEDV.md) needs only the library every app's base links."""
    lib = env.get("SBX_MODES_LIB") or str(Path.home() / "shackbox-modes" / "target" / "armv7a-none-eabihf"
                                           / "release" / "libshackbox_modes.a")
    if not Path(lib).exists():
        print(f"build: no shackbox-modes library at {lib}: no apps built")
        return []
    nm = subprocess.run(["arm-none-eabi-nm", "--defined-only", lib], env=env, capture_output=True, text=True)
    apps = []
    for name, symbol, what in APPS:
        if symbol is None or f" T {symbol}" in nm.stdout:
            apps.append(name)
        else:
            print(f"build: the library has no {what} ({symbol}): {name} not built")
    return apps


def build_apps(env, jobs, apps):
    """Each app on its own make, so that one that fails (a link error) is
    named; the others are still built. The apps built; exits naming the
    ones that failed."""
    failed = []
    for name in apps:
        cmd = ["make", "-C", REPO / "src", "-j" + jobs, "build/apps/" + name]
        print("+ " + " ".join(str(c) for c in cmd), flush=True)
        r = subprocess.run([str(c) for c in cmd], env=env)
        if r.returncode:
            print(f"build: {name} FAILED (make {r.returncode}): see the errors above", flush=True)
            failed.append(name)
    if failed:
        sys.exit("build: failed: " + ", ".join(failed) + " (the apps did not build; nothing put on the card)")
    return apps


def build_linux(args):
    if args.sim:
        build_sim()
        return
    env = dict(os.environ)
    if not args.system_gcc:
        env["PATH"] = f"{arm_gcc()}{os.pathsep}{env['PATH']}"
    elif not shutil.which("arm-none-eabi-gcc"):
        sys.exit("build: --system-gcc, but no arm-none-eabi-gcc on the PATH")
    jobs = str(os.cpu_count() or 1)

    run(["make", "-C", REPO / "src", "-j" + jobs, "all"], env=env)
    # the apps (docs/APPS.md), when the library has what they need
    apps = build_apps(env, jobs, app_images(env))
    if args.test:
        # the app to copy (docs/MAKE_AN_APP.md): it must build; it is not on the card
        build_apps(env, jobs, TEMPLATE_APPS)
        run(["make", "-C", REPO / "src", "test"], env=env)
        # the SDK's zip made, unpacked elsewhere and used (needs the whole repository, and its libraries)
        sdk = REPO.parent / "tools" / "test_sdk.py"
        if sdk.exists() and sys.platform == "linux" and platform.machine() == "x86_64":
            run([sys.executable, sdk], env=env)

    sys.path.insert(0, str(REPO / "tools" / "sharc"))
    import build_dsp
    build_dsp.build(build_dsp.get_toolchain(None), REPO / "src" / "build" / "dsp")

    if CARD.exists():
        shutil.rmtree(CARD)
    CARD.mkdir(parents=True)
    for f in ("BOOT.BIN", "app/APP.BIN", "dsp/DSPPROG.BIN"):
        shutil.copy2(REPO / "src" / "build" / f, CARD)
    if apps:
        (CARD / "APPS").mkdir()
        for f in apps:
            shutil.copy2(REPO / "src" / "build" / "apps" / f, CARD / "APPS")
    # data files made once and committed (docs/PROVENANCE.md): the world map
    for f in ("WORLD.MAP",):
        shutil.copy2(REPO / "card" / f, CARD)

    package = find_package()
    if package:
        run(["sh", REPO / "hook" / "build.sh", package.relative_to(REPO)], cwd=REPO, env=env)
        shutil.copy2(REPO / "hook" / "705SDB40.dat", CARD)   # stock lists only \IC-705\*.dat
        with tempfile.TemporaryDirectory() as d:
            run([sys.executable, REPO / "decoder" / "ic705_decode.py", package, Path(d) / "dec"])
            run([sys.executable, REPO / "tools" / "dsp_split.py", Path(d) / "dec" / "dsp.image.bin",
                 Path(d) / "split"])
            shutil.copy2(Path(d) / "split" / "FPGA.BIN", CARD)

    print("\nbuild/card/IC-705/:")
    for f in sorted(CARD.rglob("*")):
        if f.is_file():
            print(f"  {f.relative_to(CARD)}  {f.stat().st_size} bytes")
    if not package:
        print("  (no firmware/705E140.dat: FPGA.BIN and 705SDB40.dat not made; see docs/install.md)")


# ------------------------------------------------------------ Windows: in WSL

def wsl_run(wsl, script, capture=False):
    r = subprocess.run(wsl + ["--cd", "~", "-e", "bash", "-c", script],
                       capture_output=capture, text=capture)
    return r


def mirror(src_files, dst):
    """Copy the listed files into dst where they differ; remove dst's other
    files, except in what WSL_KEEP names."""
    want = set(src_files)
    for rel in src_files:
        s, d = REPO / rel, dst / rel
        st = s.stat()
        if d.exists():
            dt = d.stat()
            if dt.st_size == st.st_size and int(dt.st_mtime) == int(st.st_mtime):
                continue
        d.parent.mkdir(parents=True, exist_ok=True)
        shutil.copy2(s, d)
    for d in sorted(dst.rglob("*"), reverse=True):
        rel = d.relative_to(dst).as_posix()
        if any(rel == k or rel.startswith(k + "/") for k in WSL_KEEP) or rel.startswith(".git"):
            continue
        if d.is_file() and rel not in want:
            d.unlink()
        elif d.is_dir() and not any(d.iterdir()):
            d.rmdir()


def build_windows(args):
    wsl = ["wsl"] + (["-d", args.distro] if args.distro else [])
    r = wsl_run(wsl, "echo $HOME; echo $WSL_DISTRO_NAME", capture=True)
    if r.returncode or len(r.stdout.split()) < 2:
        sys.exit("build: needs WSL on Windows (wsl --install), with the packages build.py names")
    home, distro = r.stdout.split()[:2]
    root = Path(f"\\\\wsl.localhost\\{distro}" + home.replace("/", "\\")) / "open705"

    files = subprocess.run(["git", "ls-files", "-co", "--exclude-standard"], cwd=REPO,
                           capture_output=True, text=True, check=True).stdout.splitlines()
    files = [f for f in files if (REPO / f).is_file()]
    files += [f.relative_to(REPO).as_posix() for f in (REPO / "firmware").glob("*.dat")]
    print(f"+ copy {len(files)} files to {root}", flush=True)
    root.mkdir(exist_ok=True)
    mirror(files, root)

    opts = (" --test" if args.test else "") + (" --system-gcc" if args.system_gcc else "") + \
           (" --sim" if args.sim else "")
    print(f"+ wsl: python3 build.py{opts}", flush=True)
    if wsl_run(wsl, f"cd ~/open705 && python3 build.py{opts}").returncode:
        sys.exit("build: failed in WSL")

    if args.sim:
        print("\nthe simulator is in WSL: ~/open705/src/build/sim/shackbox-sim (docs/SIMULATOR.md)")
        return
    for sub in ("build/card", "src/build"):
        src, dst = root / sub, REPO / sub
        for f in src.rglob("*"):
            if f.is_file() and (sub == "build/card" or f.suffix in (".BIN", ".dump")):
                t = dst / f.relative_to(src)
                t.parent.mkdir(parents=True, exist_ok=True)
                shutil.copy2(f, t)
    print(f"\ncopied back: {REPO / 'build' / 'card'}")


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("--test", action="store_true", help="also run the host tests")
    ap.add_argument("--system-gcc", action="store_true", help="use arm-none-eabi-gcc from the PATH")
    ap.add_argument("--distro", help="Windows: the WSL distribution")
    ap.add_argument("--sim", action="store_true", help="only the screen simulator (docs/SIMULATOR.md)")
    args = ap.parse_args()
    if os.name == "nt":
        build_windows(args)
    else:
        build_linux(args)


if __name__ == "__main__":
    main()
