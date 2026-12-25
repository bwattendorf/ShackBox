#!/usr/bin/env python3
"""Work out, per card app, which shackbox-ffi modules and crates it needs,
and generate a small per-app static library so an app links only those.

Background (docs/cloud/b4-build-speed.md): every card app links one
122 MB libshackbox_modes.a built from crates/shackbox-ffi, which depends on
~100 mode crates. A change to any one crate recompiles that whole library
(LTO) and relinks every app. Each app in fact references only a handful of
the library's modules. A per-app library (crates/sbx-ffi-<app>) that
#[path]-includes just those modules, from the SAME source files, builds in a
fraction of the time and is relinked only when its own crates change. The
source is shared, so the C symbols and their behaviour are identical.

Usage:
    app_libs.py report            # the module/crate footprint of every app
    app_libs.py gen APP [APP...]  # write crates/sbx-ffi-<app> for each
    app_libs.py syms APP          # the library symbols the app references

Run from the repository root. `report`/`gen` call `make` in firmware/src to
expand the app source lists, so a POSIX make must be on the PATH.
"""
import json
import os
import re
import subprocess
import sys

REPO = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
SRC = os.path.join(REPO, "firmware", "src")
FFI = os.path.join(REPO, "crates", "shackbox-ffi", "src")

# page apps use $(NAME)_PAGE + $(PAGE_KIT); the rest use these source vars.
STANDALONE = {
    "XARA": "XARA_SRC", "HAMCLOCK": "HAMCLOCK_SRC", "JS8": "JS8_SRC",
    "CWSKIM": "CWSKIM_SRC", "WEFAX": "WEFAX_SRC", "JT9": "WEAK_SRC",
}
PAGE_APPS = ["NAVTEX", "ACARS", "FOX", "SAT", "MORSE", "POCSAG", "AIS",
             "DPMR", "WEATHER", "WLGW", "HELL", "SSTV", "RTTY", "PSK",
             "OLIVIA", "ARDOP", "WINLINK"]


def make_var(name):
    rule = "print-%%:\n\t@echo $(%s)\n" % name
    out = subprocess.run(
        ["make", "-s", "-C", SRC, "-f", "Makefile", "-f", "/dev/stdin",
         "print-" + name],
        input=rule, capture_output=True, text=True)
    return out.stdout.split()


def ffi_map():
    """symbol->module, module->crate:: refs, module->extern crates."""
    members = json.loads(subprocess.run(
        ["cargo", "metadata", "--no-deps", "--format-version", "1"],
        cwd=REPO, capture_output=True, text=True).stdout)
    crate_us = {}
    for pkg in members["packages"]:
        crate_us[pkg["name"].replace("-", "_")] = pkg["name"]
    exp, refs, crates = {}, {}, {}
    for fn in sorted(os.listdir(FFI)):
        if not fn.endswith(".rs") or fn == "lib.rs":
            continue
        mod = fn[:-3]
        s = open(os.path.join(FFI, fn), errors="ignore").read()
        for m in re.finditer(
                r'#\[no_mangle\][^\n]*\n\s*(?:pub\s+)?(?:unsafe\s+)?'
                r'extern\s+"C"\s+fn\s+(\w+)', s):
            exp[m.group(1)] = mod
        for m in re.finditer(
                r'#\[no_mangle\][^\n]*\n\s*(?:pub\s+)?static\s+(?:mut\s+)?(\w+)',
                s):
            exp[m.group(1)] = mod
        for m in re.finditer(r'#\[export_name\s*=\s*"([^"]+)"\]', s):
            exp[m.group(1)] = mod
        refs[mod] = set(re.findall(r'crate::(\w+)', s))
        used = set()
        for ident in set(re.findall(r'\b([a-z][a-z0-9_]+)::', s)):
            if ident in crate_us:
                used.add(crate_us[ident])
        crates[mod] = used
    return exp, refs, crates


def app_files(app):
    if app in STANDALONE:
        return make_var(STANDALONE[app])
    if app == "APPBIN":
        return make_var("APP_SRC")
    return make_var(app + "_PAGE") + make_var("PAGE_KIT")


def app_deps(app, exp, refs, crates):
    symset = set(exp)
    used_mods, refsyms = set(), set()
    for f in app_files(app):
        p = os.path.join(SRC, f)
        if not os.path.isfile(p):
            continue
        txt = open(p, errors="ignore").read()
        hit = set(re.findall(r'\b\w+\b', txt)) & symset
        refsyms |= hit
        for s in hit:
            used_mods.add(exp[s])
    # transitive crate::<module> closure
    seen, stack = set(), list(used_mods)
    while stack:
        m = stack.pop()
        if m in seen:
            continue
        seen.add(m)
        for r in refs.get(m, ()):
            if r in refs and r not in seen:
                stack.append(r)
    cr = set()
    for m in seen:
        cr |= crates.get(m, set())
    # crate:: refs that are NOT module files -> crate-root helpers
    nonmod = set()
    for m in seen:
        for x in refs.get(m, ()):
            if x not in refs:
                nonmod.add(x)
    nonmod.discard("SHARED")  # test-only, excluded by [lib] test = false
    return sorted(refsyms), sorted(seen), sorted(cr), sorted(nonmod)


def report():
    exp, refs, crates = ffi_map()
    apps = PAGE_APPS + list(STANDALONE) + ["APPBIN"]
    rows = []
    for a in apps:
        syms, mods, cr, nonmod = app_deps(a, exp, refs, crates)
        rows.append((a, len(syms), len(mods), len(cr), nonmod))
    rows.sort(key=lambda r: r[2])
    print("%d ffi modules total\n" % len(refs))
    print("%-10s %-5s %-8s %-7s %s" % ("app", "syms", "modules", "crates",
                                       "crate-root helpers"))
    for a, ns, nm, nc, nonmod in rows:
        note = (" needs: " + ",".join(nonmod)) if nonmod else ""
        print("%-10s %-5d %d/%-6d %-7d%s" % (a, ns, nm, len(refs), nc, note))


CRATE_DIR_BY_NAME = None


def crate_dir(cratename):
    global CRATE_DIR_BY_NAME
    if CRATE_DIR_BY_NAME is None:
        md = json.loads(subprocess.run(
            ["cargo", "metadata", "--no-deps", "--format-version", "1"],
            cwd=REPO, capture_output=True, text=True).stdout)
        CRATE_DIR_BY_NAME = {}
        for pkg in md["packages"]:
            d = os.path.relpath(os.path.dirname(pkg["manifest_path"]), REPO)
            CRATE_DIR_BY_NAME[pkg["name"]] = d
    return CRATE_DIR_BY_NAME[cratename]


def gen(app):
    exp, refs, crates = ffi_map()
    syms, mods, cr, nonmod = app_deps(app, exp, refs, crates)
    if nonmod:
        print("SKIP %s: references crate-root helpers %s (move them to a "
              "shared crate first)" % (app, nonmod), file=sys.stderr)
        return False
    # Every per-app library is a no_std staticlib for the radio, so it needs
    # the one global allocator (xara_heap::global::HEAP) and a panic handler,
    # exactly as crates/shackbox-ffi/src/lib.rs provides them. xara_heap only
    # defines the allocator over memory the firmware lends (sbx_xara_heap, in
    # xara_if, which non-XARA apps never call), so including it here changes
    # nothing: the allocator starts empty, as it does in the whole library.
    if "xara_heap" not in mods:
        mods = sorted(set(mods) | {"xara_heap"})
    slug = app.lower()
    outdir = os.path.join(REPO, "crates", "sbx-ffi-" + slug)
    os.makedirs(os.path.join(outdir, "src"), exist_ok=True)
    deplines = ['%s = { path = "../%s" }'
                % (c, os.path.basename(crate_dir(c))) for c in cr]
    # libm is a crates.io dependency, not a workspace crate, so it is not in
    # the crate list; add it when an included module calls it.
    if any(re.search(r'\blibm::',
                     open(os.path.join(FFI, m + ".rs"), errors="ignore").read())
           for m in mods):
        deplines.append('libm = "0.2"')
    deps = "\n".join(deplines)
    cargo = """[package]
name = "sbx-ffi-%s"
description = "Per-app C interface for %s.BIN: only the shackbox-ffi modules it links (generated by firmware/tools/app_libs.py)"
version.workspace = true
edition.workspace = true
license.workspace = true
authors.workspace = true

[lib]
name = "shackbox_ffi_%s"
crate-type = ["staticlib", "rlib"]
test = false
doctest = false

[dependencies]
%s
""" % (slug, app, slug, deps)
    open(os.path.join(outdir, "Cargo.toml"), "w").write(cargo)
    body = ["//! Per-app C interface for %s.BIN. GENERATED by" % app,
            "//! firmware/tools/app_libs.py; do not edit by hand.",
            "//!",
            "//! Each module below is the SAME source as",
            "//! crates/shackbox-ffi/src, pulled in with #[path], so the C",
            "//! symbols and their behaviour are identical. This crate links",
            "//! only the modules %s.BIN references, so it builds far faster" % app,
            "//! than the whole library and relinks only when its own crates",
            "//! change. See docs/cloud/b4-build-speed.md.",
            '#![cfg_attr(target_os = "none", no_std)]',
            "// A subset view of the shared modules: items used only by other",
            "// apps' modules are not dead code in the whole library.",
            "#![allow(dead_code)]",
            "",
            "extern crate alloc;",
            ""]
    for m in mods:
        body.append('#[path = "../../shackbox-ffi/src/%s.rs"]' % m)
        body.append("pub mod %s;" % m)
    body += [
        "",
        "// The radio's panic handler, as in crates/shackbox-ffi/src/lib.rs.",
        "// Only for the bare-metal target; on a PC std provides one.",
        '#[cfg(all(not(test), target_os = "none"))]',
        "#[panic_handler]",
        "fn panic(_: &core::panic::PanicInfo) -> ! {",
        "    loop {}",
        "}",
    ]
    open(os.path.join(outdir, "src", "lib.rs"), "w").write(
        "\n".join(body) + "\n")
    print("wrote %s  (%d modules, %d crates)" % (outdir, len(mods), len(cr)))
    return True


if __name__ == "__main__":
    if len(sys.argv) < 2 or sys.argv[1] == "report":
        report()
    elif sys.argv[1] == "gen":
        for a in sys.argv[2:]:
            gen(a)
    elif sys.argv[1] == "syms":
        exp, refs, crates = ffi_map()
        syms, mods, cr, nonmod = app_deps(sys.argv[2], exp, refs, crates)
        print("\n".join(syms))
    else:
        print(__doc__)
        sys.exit(2)
