#!/usr/bin/env python3
"""Build the IC-7300 apps' module folders for JJ1BBY's tool (ic_cfw_apps).

    python3 tools/build.py [wwv hell jt9] [--out DIR] [--sdk PATH/TO/ic_cfw_apps]

Each app is Rust. This compiles it for the radio's processor into one
assembly file and puts it beside its module.toml in DIR/shackbox_<app>
(ic7300/out/mods without --out). Copy those folders into the tool's mods/ and
build them like any other app: LAPTOP.md. With --sdk, the tool's own checks
of the module file and of the assembly are run here too; Icom's firmware is
not needed for that.

It refuses an app that asks to transmit, that calls anything outside the
SDK, or that could stop inside the radio's own threads.
"""
import argparse
import re
import subprocess
import sys
import tomllib
from pathlib import Path

HERE = Path(__file__).resolve().parent.parent
TARGET = "armv7a-none-eabihf"
# d16 to d31 are lost when the radio changes thread; no NEON for the same reason
FEATURES = "+thumb-mode,-d32,-neon"
# Left for what the radio's own functions (the SD card's above all) take of an
# app's stack; not measured, a guess on the safe side.
SYSTEM_STACK = 4096
HOOKS = ("on_audio", "on_tick", "on_touch", "on_key", "on_launch", "on_stop")
WIDE = re.compile(r"\b[dD](1[6-9]|2\d|3[01])\b|\b[qQ]\d+\b")
FLOAT = re.compile(r"^\s*v[a-z]+[.\s]")


def functions(asm: str) -> dict[str, list[str]]:
    """The code lines of every function in the assembly."""
    out, name = {}, None
    names = set(re.findall(r"^\s*\.type\s+(\S+),%function", asm, re.M))
    for line in asm.splitlines():
        m = re.match(r"^(\S+):", line)
        if m and m[1] in names:
            name = m[1]
            out[name] = []
        elif name and line.startswith("\t") and not line.startswith("\t."):
            out[name].append(line)
    return out


def calls(funcs: dict[str, list[str]], f: str) -> set[str]:
    """The app's own functions that `f` branches to; an address taken, as
    that of the app's thread, does not count."""
    found = (re.match(r"^\t(b\w*)(?:\.\w)?\t(\S+)", line) for line in funcs.get(f, []))
    return {m[2] for m in found if m and m[2] in funcs and (m[2] != f or m[1] == "bl")}


def reached(funcs: dict[str, list[str]], start: str) -> set[str]:
    """What a function calls, and what those call."""
    seen, todo = set(), [start]
    while todo:
        f = todo.pop()
        if f in seen:
            continue
        seen.add(f)
        todo += calls(funcs, f)
    return seen


def plain(asm: str) -> str:
    """Without the debugging information of Rust's own library, which gcc's
    assembler does not read, and without the calling-convention mark: the
    tool compiles "softfp" and this is "hard". They differ for floating
    point passed between functions, and none passes between the app and the
    SDK (kit/src/sys.rs has only integers and pointers)."""
    out, skip = [], False
    for line in asm.splitlines():
        if re.match(r"^\s*\.(section|text|data|bss)\b", line):
            skip = ".debug_" in line
        if skip or re.match(r"^\s*\.(loc|file|cfi_\w+)\b", line) or re.match(r"^\s*\.eabi_attribute\s+28,", line):
            continue
        out.append(line)
    return "\n".join(out) + "\n"


def movable(asm: str) -> str:
    """Rust's own library comes as ARM code, ours is Thumb. The loader moves
    an app to its place, and knows addresses in Thumb's movw / movt and in
    data, not in ARM's movw / movt: those become a load from data."""
    out, arm, pairs = [], False, {}
    for line in asm.splitlines():
        if re.match(r"^\s*\.code\s", line):
            arm, pairs = "32" in line, {}
        m = arm and re.match(r"^\t(movw|movt)\t(\w+), #?:(lower|upper)16:(\S+)$", line)
        if m and m[1] == "movw":
            pairs[m[2]] = m[4]
            line = f"\tldr\t{m[2]}, ={m[4]}"
        elif m:
            if pairs.get(m[2]) != m[4]:
                sys.exit(f"an address the loader can not move: {line.strip()}")
            continue
        elif arm and (":lower16:" in line or ":upper16:" in line):
            sys.exit(f"an address the loader can not move: {line.strip()}")
        if arm and re.match(r"^\.Lfunc_end\d+:", line):
            out.append("\t.ltorg")
        out.append(line)
    return "\n".join(out) + "\n"


def adjacent(asm: str) -> str:
    """Each Thumb movt straight after its movw. The loader's tool pairs a
    movt with the nearest movw of the same address and register: where the
    compiler loads one address twice close together, a movt left further
    from its own movw than from the next one is paired wrongly."""
    lines = asm.splitlines()
    for i in range(len(lines)):
        m = re.match(r"^\tmovw\t(\w+), :lower16:(\S+)$", lines[i])
        if not m:
            continue
        reg, sym = m[1], m[2]
        for j in range(i + 1, len(lines)):
            line = lines[j]
            if line == f"\tmovt\t{reg}, :upper16:{sym}":
                lines.insert(i + 1, lines.pop(j))
                break
            # only past plain instructions that do not name the register
            if not re.match(r"^\t[a-z]", line) or re.match(r"^\t(b|cb|tb|it|pop|ldm)", line) or re.search(rf"\b{reg}\b", line):
                break
    return "\n".join(lines) + "\n"


def regs(text: str) -> int:
    """How many registers a push list names: "r4, r5, r6-r8, lr"."""
    n = 0
    for part in text.split(","):
        ends = [int(x) for x in re.findall(r"[rd](\d+)", part)]
        n += ends[1] - ends[0] + 1 if len(ends) == 2 else 1
    return n


def frame(app: str, name: str, lines: list[str]) -> int:
    """The bytes of stack a function takes for itself."""
    n = 0
    for line in lines:
        line = line.split("@")[0].strip()
        if m := re.match(r"(v?)push(?:\.w)?\s+\{(.*)\}", line):
            n += regs(m[2]) * (8 if m[1] else 4)
        elif m := re.match(r"subw?(?:\.w)?\s+sp,\s*(?:sp,\s*)?#(\d+)", line):
            n += int(m[1])
        elif m := re.match(r"str\S*\s.*\[sp, #-(\d+)\]!", line):
            n += int(m[1])
        elif re.match(r"(sub|mov|add|and|bic|bfc)\S*\s+sp,", line) and not re.match(r"add\S*\s+sp,.*#|mov\S*\s+sp, (r7|r11)$|sub\S*\s+sp, (r7|r11), #", line):
            sys.exit(f"{app}: {name} moves the stack in a way not understood: {line}")
        elif re.match(r"blx?\s+r\d+", line):
            sys.exit(f"{app}: {name} calls through a pointer, its stack is not known")
    return n


def deepest(app: str, funcs: dict[str, list[str]], f: str, on: tuple = ()) -> int:
    """The most stack in use below a call of `f`, in the app's own code."""
    if f in on:
        sys.exit(f"{app}: {f} calls itself, its stack is not known")
    under = [deepest(app, funcs, g, (*on, f)) for g in calls(funcs, f)]
    return frame(app, f, funcs[f]) + max(under, default=0)


def check(app: str, asm: str, spec: dict) -> None:
    perms = spec["permissions"]["list"] + spec["permissions"].get("optional", [])
    if any(p.startswith("tx") or p == "raw" for p in perms):
        sys.exit(f"{app}: asks to transmit")
    if "ic_tx" in asm or "ic_cw_send" in asm or "ic_voice" in asm:
        sys.exit(f"{app}: names a transmit function")
    funcs = functions(asm)
    for h in HOOKS:
        if h not in funcs:
            sys.exit(f"{app}: {h} is missing")
    for f, lines in funcs.items():
        for line in lines:
            if WIDE.search(line.split("@")[0]):
                sys.exit(f"{app}: {f} uses a register the radio does not keep: {line.strip()}")
    # A panic can only be stood in the app's own thread.
    for h in HOOKS:
        for f in sorted(reached(funcs, h)):
            if "panic" in f:
                sys.exit(f"{app}: {h} can reach {f}")
    for f in reached(funcs, "on_audio"):
        for line in funcs[f]:
            if FLOAT.match(line):
                sys.exit(f"{app}: floating point in the audio interrupt: {line.strip()}")
            if re.match(r"^\s*bl[x]?\s", line):
                sys.exit(f"{app}: a call from the audio interrupt: {line.strip()}")


def check_stack(app: str, asm: str) -> None:
    funcs = functions(asm)
    worker = [f for f in funcs if f.endswith("6worker")]
    if len(worker) != 1:
        sys.exit(f"{app}: the app's thread was not found")
    asked = re.search(r"STACK: u32 = ([\d_]+);", (HERE / "apps" / app / "src" / "lib.rs").read_text(encoding="utf-8"))
    room, own = int(asked[1].replace("_", "")), deepest(app, funcs, worker[0])
    print(f"{app}: the thread's stack: {own} bytes at the deepest of {room}, before the radio's own functions")
    if own + SYSTEM_STACK > room:
        sys.exit(f"{app}: {room - own} bytes are left for the radio's functions, {SYSTEM_STACK} wanted")


def build(app: str, out: Path) -> Path:
    spec_file = HERE / "modules" / app / "module.toml"
    spec = tomllib.loads(spec_file.read_text(encoding="utf-8"))
    target = HERE / "target"
    subprocess.run(
        ["cargo", "rustc", "-q", "--release", "-p", f"app-{app}", "--target", TARGET,
         "--target-dir", str(target), "--config", f'target.{TARGET}.rustflags=["-Ctarget-feature={FEATURES}","-Cllvm-args=-enable-tail-merge=false"]',
         "--crate-type", "staticlib", "--", "--emit", "asm"], cwd=HERE, check=True)
    found = sorted((target / TARGET / "release" / "deps").glob(f"app_{app}-*.s"), key=lambda p: p.stat().st_mtime)
    asm = adjacent(movable(plain(found[-1].read_text(encoding="utf-8"))))
    check(app, asm, spec)
    check_stack(app, asm)
    d = out / f"shackbox_{app}"
    (d / "src").mkdir(parents=True, exist_ok=True)
    (d / "src" / "app.S").write_text(asm, encoding="utf-8", newline="\n")
    (d / "module.toml").write_text(spec_file.read_text(encoding="utf-8"), encoding="utf-8", newline="\n")
    return d


def sdk_check(sdk: Path, dirs: list[Path]) -> None:
    """The tool's own link of each module, its checks and its sizes."""
    import os
    os.environ.setdefault("IC_EMULATOR", str(sdk.parent / "ic705-emulator"))
    sys.path.insert(0, str(sdk))
    from tools.ic705mod import harness as H, split as S
    prof = [p for p in H.all_profiles() if p.id == "7300-1.43"][0]
    model, fpu = H.target(prof)
    out = HERE / "out" / "check"
    out.mkdir(parents=True, exist_ok=True)
    resident, syms, end, _, _ = S.build_resident(prof, out, loader=True, icm=4)
    lo, hi = H.run_area(prof)
    base = syms["__module_base"]
    big = prof.data["memory"]["heap_a"][1] - syms["ic__heap_a_floor"]
    print(f"room for an app: {hi - base} bytes of code and small data, {big} bytes of memory")
    for d in dirs:
        m = H.Module.load(d)
        H.check_combination([m], prof)
        H.check_model([m], model, prof, combined=False)
        obj = out / m.path.name
        obj.mkdir(exist_ok=True)
        values = {s.key: s.check(s.default) for s in m.settings}
        elf, img, size, _, _, far = S.build_module(prof, m, values, resident, base, obj, S.module_far(m, True), fpu, 4)
        H.check_resources(m, {"code_bytes": len(img), "ram_bytes": size - len(img) + far})
        if base + size > hi or far > big:
            sys.exit(f"{m.id}: does not fit")
        print(f"{m.path.name}: code {len(img)}, area {size} of {hi - base}, memory {far} of {big}")


def main() -> None:
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("apps", nargs="*", default=sorted(p.name for p in (HERE / "modules").iterdir() if p.is_dir()))
    ap.add_argument("--out", type=Path, default=HERE / "out" / "mods")
    ap.add_argument("--sdk", type=Path)
    a = ap.parse_args()
    dirs = [build(app, a.out.resolve()) for app in a.apps]
    for d in dirs:
        print(d)
    if a.sdk:
        sdk_check(a.sdk.resolve(), dirs)


if __name__ == "__main__":
    main()
