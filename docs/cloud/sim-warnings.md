# cloud/sim-warnings

Branched from `origin/bench-1223`. Fixes the two old build warnings and the
simulator build complaint, both at the lines named in the task. Only
`firmware/src/app/dvdir_pick.c`, `firmware/src/app/wx_ui.c` and a test for
them were changed; no other firmware file, no `site/`, no `CLAUDE.md`.

## Built (fixed)

### dvdir_pick.c:91 — `%d` on an `int32_t`
`format(f->port, sizeof f->port, "%d", e->port)` with `e->port` an
`int32_t`. On the radio's `arm-none-eabi` target `int32_t` is `long int`
(`__INT32_TYPE__` = `long int`), so `%d` (an `int`) mismatches the argument:

```
app/dvdir_pick.c:91:43: warning: format '%d' expects argument of type 'int',
  but argument 4 has type 'int32_t' {aka 'long int'} [-Wformat=]
```

The port is already range-checked to 0..65535 just above (so it is a small
non-negative value), so the fix casts it to `int`, matching the house style
in `app/hs_set.c` (which casts the same port to `(unsigned)` for `%u`):

```c
format(f->port, sizeof f->port, "%d", (int)e->port);
```

This warning shows ONLY on the ARM build: on the host `int32_t` is `int`,
and the host test and simulator builds pass `-Wno-format` (uint32_t is
`unsigned long` on ARM but `unsigned int` on the host, src/Makefile).

### wx_ui.c:236 — `tr(cond ? A : B)`
`tr(id)` is `lang_str_((id), id##_EN)`. The `##` pastes `_EN` onto the LAST
token only, so `tr(f->unchecked ? STR_WX_FETCHED_UNCHECKED : STR_WX_FETCHED)`
made the English-fallback argument
`f->unchecked ? STR_WX_FETCHED_UNCHECKED : STR_WX_FETCHED_EN` — a conditional
mixing an enum id (integer) with a string literal (pointer):

```
app/wx_ui.c:236:97: warning: pointer/integer type mismatch in conditional expression
  note: in definition of macro 'tr'   #define tr(id) lang_str_((id), id##_EN)
```

(The displayed string was in fact right — `lang_str_` ignores the fallback
and returns `lang_str(id)`, and the chosen `id` was correct — so there was
no runtime defect, only the warning.) This one is NOT a format warning, so
it also shows on the host/simulator build, which is the "simulator build
failure at wx_ui.c:236" in the task. The fix selects between two whole
`tr()` calls, so each gets a plain id and `##_EN` pastes correctly:

```c
lv_snprintf(u.plan_text, sizeof u.plan_text,
            f->unchecked ? tr(STR_WX_FETCHED_UNCHECKED) : tr(STR_WX_FETCHED),
            wx_res_name(f->last_res));
```

## Tested

- `tests/test_sim_warnings.sh` (new): a warning regression for the two files.
  It compiles each real file with `-Werror`: the host simulator build (always
  run; catches wx_ui.c:236) and, when `arm-none-eabi-gcc` and the FreeRTOS
  headers are present, the ARM build (catches dvdir_pick.c:91). With the old
  code it reports `4 checks, 3 failed`; with the fix, `4 checks, 0 failed`.
  Verified fails-first by reintroducing both bugs, then passes-after.
  It is not wired into `make test` because this branch may not change the
  Makefile; the laptop can add it with one line if wanted.
- `arm-none-eabi-gcc -Werror` on both files: errors before the fix (format /
  pointer-integer), clean after. (`gcc-arm-none-eabi` + `libnewlib-arm-none-eabi`
  installed in this container only to reproduce the ARM warnings.)
- The host simulator build (`make -C src sim SDL=0`) recompiles both files
  with no warnings and links `build/sim/shackbox-sim`.
- The existing wired `test_dvdir_pick` still passes (117 checks, 0 failed);
  it formats non-zero ports (42000, 62031) through line 91, so it guards that
  the `(int)` cast did not change behaviour.

## Not done

- Nothing keys a radio; no `tx_guard`, Transmit or Max TX Power change.
- The full `make test` host suite was not run end to end here (it needs the
  Rust host library build); only the affected wired test and the sim build
  were run. The ARM toolchain used is the Ubuntu `gcc-arm-none-eabi`, not the
  project's pinned toolchain, but the warnings and their absence reproduce on
  both.
