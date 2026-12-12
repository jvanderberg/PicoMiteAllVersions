# Upstream true-up plan (V8)

Bring the fork level with upstream MMBasic on **correctness** and **portable
features** as of `UKTailwind/PicoMite` V8.00.00RC1, without merging, and
without giving up our architecture (HAL split, FRUN VM, host/web/ESP32/x86
ports).

- **Survey (the evidence for every item below):** [`upstream-trueup/survey.md`](upstream-trueup/survey.md).
  Item IDs (M1, W3, V2 …) refer to its tables.
- **Upstream reference:** `UKTailwind/PicoMite` at `105ffce` (2026-12-06,
  V8.00.00RC1). It has real history and tags, so every port cites an upstream
  commit.
- **Our baseline:** `main` at `603391f`.
- **Supersedes** [`upstream-catchup-plan.md`](upstream-catchup-plan.md)
  (baselined on the now-frozen `PicoMiteAllVersions` at 6.02.02B0). Its done
  items (TRIM$, REDIM, TYPE/STRUCT, TILEMAP + TILEMAP SPRITE, FLASH LOAD IMAGE,
  `re.c`) stay done; its open Tier 2/3 items are re-ranked here.

## Principles

1. **Manual ports by feature, never a merge.** Upstream's core files are 2–5×
   ours and organised differently. Read the upstream commit, port the minimum
   behaviour into our file, keep surrounding code untouched.
2. **Bugs before features.** Every bug in survey §2 is fixed before feature work
   starts, starting with memory safety. These ship continuously, not in a big
   batch at the end.
3. **Both engines, one behaviour.** A fix or feature that touches the language
   lands in the interpreter **and** the VM (`bc_source.c` / `bc_vm.c`) in the
   same change, or the VM refuses the construct with a clear compile error. No
   new silent divergence; existing divergences (§2.3) are bugs on this plan.
4. **Every item gets a regression test** in `ports/host_native/tests/`
   (default compare mode, interp vs VM). The test asserts the expected value in
   BASIC (`If x <> 5 Then Error "…"`), so a bug shared by both engines still
   fails. Use `RUN_ARGS: --interp` only for constructs the VM intentionally
   refuses, with a comment saying why.
5. **HAL standard holds.** No new `#if` on target or port-config macros in
   core/shared, no `if (HAL_PORT_*)` folds. Device-specific pieces go behind a
   hook or a driver pair. `tools/check_hal_purity.sh` stays green.
6. **Interpreter functional parity** (decided 2026-12-07). Every language
   feature and command behaves as upstream's does; a BASIC program written
   for upstream V8 runs the same on our builds, within the hardware each
   target has. Performance internals are adopted where they pay for us.
7. **Attribution.** Commit messages cite the upstream commit:
   `Port from UKTailwind/PicoMite 748fdc4 (#70): STR2BIN stack overrun`.
   The `Version.h` copyright line stays intact.

## Gates

| When | Gate |
|---|---|
| Every commit | `cd ports/host_native && ./build.sh && ./run_tests.sh` (default mode) |
| End of each batch | `tools/validate_all.sh` (purity, host, stdio, ansi, wasm if emcc is sourced, `buildall.sh`) |
| Batches touching shared sources | Mirror new files into the `mmbasic_stdio` and `mmbasic_ansi` Makefiles; check the pc386 floppy size (`ports/pc386`) — VM/core growth can overflow it |
| Before push | `clang-format` 21.1.8 check, per CI |
| Device-facing batches (T3, T6 audio, T8) | Flash and run on PicoCalc RP2040 + RP2350 hardware, after Josh confirms the port is free |

## Branching (decision needed — see Open decisions)

Proposed: **fix batches (T0–T2) go to `main` via normal PRs**, because they are
host-testable and holding memory-safety fixes back helps no one. Feature
batches (T3–T8) use per-batch branches `trueup/<batch>` and merge to `main`
after the gates above plus device validation where marked. This replaces the
old plan's "everything waits on `catchup-integration`" rule.

## Batches

### T0 — Setup (prerequisite for everything)

- [ ] Add the new upstream as a read-only remote:
  `git remote add picomite https://github.com/UKTailwind/PicoMite.git` (keep
  `upstream` for the frozen repo's history).
- [x] **Host tick timer in `mmbasic_test`** (survey §2.5). `SETTICK` counters
  advance from the shared runtime on every port that uses
  `runtime_interrupt.c`, and SETTICK / ON KEY / MATH PID dispatch is shared.
  Test `t259_settick`.
- [x] `run_tests.sh` reports a crashing program (signal exit) as a failure
  with the signal name.
- [x] Mark `docs/upstream-catchup-plan.md` superseded (banner pointing here).

### T1 — Memory safety (survey §2.1)

One commit per item (or per tightly-related pair), each with a test that
crashed or corrupted before the fix.

- [x] M1 `STR2BIN` overrun — `748fdc4`; test `t274_str2bin_long_string`
- [x] M2 tokeniser MIN/MAX rewrite overflow; refuse a tokenised line > 255
  bytes with `Line is too long` (do not adopt upstream's other line-length
  changes). Fix V6 (VM rejects the same line) in the same change. Every
  loader (host, flash, XMODEM, VM source) refuses the line; tests
  `t271_long_line_min_calls`, fidelity `v06` (fixed).
- [x] M3 `DIM … LENGTH n = "longer"` — `9749c83`: "String too long", as
  upstream; test `t276_dim_length_initialiser`.
- [x] M4 `FORMAT$` buffer — `02120e4`; test `t275_format_long_result`
- [x] M5 `LONGSTRING LOAD/LEFT/RIGHT/MID/COPY` — `8d44510`; test `t273_string_buffer_bounds`
- [x] M6 `LGETSTR$` off-by-one — `3654b6e`; test `t273_string_buffer_bounds`
- [x] M7 `LINSTR` negative start — `7b807c7`; test `t273_string_buffer_bounds`.
  The regular-expression forms of `INSTR`/`LINSTR` were stubs off the Pico:
  every port now links `third_party/regex/regex.c`, and the VM bridges the
  four-argument `INSTR`.
- [x] M8 `MATH AES128/BASE64` output LENGTH — `51a1a57`; test `t277_base64_short_output`
- [x] M9 BLIT odd-width nibble buffers (5 sites) — `4f51062` (device display
  paths; no host test)
- [x] M10 `LOAD JPG` greyscale row overrun — `8ade6c8` (device decode path)
- [x] M11 `SPRITE LOAD` bounds — `830e0cf`, `0c918d8` (device sprite path)
- [x] M12 path-buffer length checks in `FileIO.c` — `0518dfc`: one checked
  `splitfilepath` for OPEN/LOAD/KILL/COPY/FILES/RENAME, checked `fullpath`,
  CHDIR, MKDIR/RMDIR, `#INCLUDE`; device `FF_MAX_LFN` 64 so the buffers hold
  the manual's 63 characters. Test `t280_long_file_names` (interpreter; the
  VM's own path code is compiler-plan C20).
- [x] M13 `MATH CHI` table index; tests `t273`, `t278_chi_needs_2d_table`,
  `t279_chi_option_base_1`
- [x] M14 hxcmod pattern/song bounds — `1da5d48`
- [x] M15 heap-start block never freed (`>` → `>=`) — `b61ed31`. A
  string-heavy host benchmark ran in the same time with the same free RAM
  before and after.
- [x] M16 `EXECUTE "runs = 5"` parsed as RUN — `94d4da1`; test `t273_string_buffer_bounds`
- [x] M17 `pinlist[]`/`i2clist[]` stale tokens: `ListPins()` (MM_Misc.c,
  sharing MM.INFO's PINNO/PIN code) and `ListSystemI2C()` (I2C.c) replace
  both stored programs. Test `t281_list_pins_i2c` (the host has no pins or
  system I2C, so it checks the errors and that no variables are left).
- [x] Re-check the "Suspected" bounds items (§2.4: PNG size overflow) and fix
  those that hold up: upng refuses a width or height of 0 or over 16384, and
  sizes its buffers in 64 bits (its inflate buffer had been one byte a
  scanline short for some narrow images).

Exit: all T1 tests green in compare mode; `validate_all.sh` green.

### T2 — Wrong results and engine divergence (survey §2.2, §2.3, §2.4)

- [x] W1 one-letter SUB skips next line — ported from the new repo's
  `9c1aeb9` (ExecuteProgram and `makeargs` after THEN/ELSE); test
  `t262_one_letter_sub_call`.
- [x] W2/W3 DO and bare NEXT in recursive SUBs — `74f8f23`; test
  `t282_recursive_do_next`.
- [x] W4 `ON ERROR SKIP` count consumed inside called FUNCTION — `74f8f23`;
  test `t283_error_skip_function_depth`.
- [ ] V1 (VM never sets `MM.ERRMSG$`/`MM.ERRNO` under ON ERROR SKIP) and V2
  (FORMAT$ error under ON ERROR SKIP corrupts VM PC/stack): the VM's
  error-recovery path, in the compiler plan's VM batch. Fidelity test
  `v01_errmsg_under_skip`.
- [x] W5 assignment on first `=` (interp `cmd_let` and `bc_source.c`) — `ad5caaf`;
  tests `t284_assign_after_bracket`, `t290_operator_tokens_statement`.
- [x] W6 struct member as index — V7 RC1 #7; test `t291_struct_member_index`.
- [x] W7 `SUB MM.END` on falling off the end (both engines) — `8a9e3b6`; tests
  `t288_mm_end_implied`, `t289_mm_end_explicit`.
- [x] W8 `CHOICE` truthiness (both engines): any non-zero condition is true;
  the VM compiles CHOICE natively. Test `t272_runtime_typed_functions`.
- [x] W9 `ERROR "50% off"` format string — `3bc65b5`; test `t285_error_format_string`.
- [x] W10 `MySub (a-b)\8-1` argument parsing (interp) and VM support — V7 RC5;
  tests `t292_sub_call_bracket_end`, `t293_sub_call_bracket_forms`.
- [x] W11 `REDIM` 32-char truncation — `884269c`; test `t286_redim_long_argument`.
- [x] Numbers: W12 `-INF`/`NAN` printing, W13 `INT`/`FIX` range error (and
  make the VM raise the same error), W14 `ABS`/`SGN` range, W15 32-bit index
  wrap, W16 integer `^` step cap — all from the 6.04 "Numbers" list. Tests
  `t294_numbers`, `t295_int_too_large`, `t296_fix_too_large`,
  `t297_index_beyond_32_bits`.
- [x] W17 `MATH RANDOMIZE` seed 0, ≥2^31, 69069 multiplier — `4861a1a`; test
  `t287_math_randomize_seed`.
- [ ] V3 whole-array copy: until T4 lands the feature, make the VM refuse
  `a() = b()` exactly as the interpreter does.
- [x] V4 `DO UNTIL`: implement in the interpreter (feature is in T4, but the
  divergence is a bug, so it lands here). Fidelity test `v04_do_until`.
- [x] V5 VM "Duplicate label" on `T : T : T`. The VM now uses the
  tokeniser's label rule: only at the start of a line, colon directly after
  the name. Fidelity test `v05_repeated_sub_call`.
- [ ] V7 VM support for `MM.INFO(…)` (bridge it); V8 `STR$(x, m, n)` format
  arguments in the VM.
- [x] V9 `MM.INFO(CPUSPEED)`: every port now runs the device `fun_info`
  (`shared/mmbasic/mm_info_shared.c`), with board hooks for the hardware
  keys, which also closes the rest of the host's MM.INFO gap. Fidelity test
  `v09_cpuspeed_string`, test `t298_mm_info_shared`.
- [x] §2.4 ON ERROR IGNORE lost across interrupts (`runtime/runtime_interrupt.c`).
  The interrupted code's ON ERROR mode is saved as-is, as upstream's #86
  (`bc6f1d7`) does. Test `t260_on_error_interrupt`.
- [x] `MATH PID START` scheduled the first callback in milliseconds instead
  of seconds (`MATHS.c`, upstream 6.04). Test `t261_math_pid_interval`.
- [x] §2.4 REPL-state bugs (#35, #87, #94), PRINT comma/TAB columns (#37,
  #38), CIRCLE gaps (`79168bf`), ON KEY left armed: all reproduced, all fixed.
  #87/#94: REPL shim tests `sub_call_after_error_in_sub`,
  `continue_in_sub_keeps_*`, `continue_after_inspecting`,
  `continue_after_prompt_call`. #37/#38: `t299_print_columns` (the VM's
  file column is V11). CIRCLE: `t301_circle_aspect_outline` (one outline
  routine now serves both engines). ON KEY: shim test `on_key_disarmed_at_end`,
  plus `t300_on_key_select` for the host delivering the ON KEY key.
- [x] Found along the way: VM `EXIT FOR` leaked a FOR-stack entry (32 early
  exits overflowed; `t302_exit_for_stack`); a DIM line mixing arrays and
  scalars left the VM's scalars float (`t303_dim_mixed_types`); PEEK/POKE
  were narrow copies on host/ESP32/pc386 (POKE a no-op, BLIT MEMORY a NULL
  read) — now one shared implementation (`shared/mmbasic/mm_peek_shared.c`)
  with 64-bit-clean addresses (`t304_peek_poke`); the host drew nothing for
  BLIT MEMORY/COMPRESSED without a framebuffer and its RGB121 palette was
  black until the first error.
- [x] §2.4 off-screen rectangles: upstream's `ClipRectangle` in every
  driver's `DrawRectangle` (`t305_clip_offscreen`). DIR$/KILL loop: doesn't
  apply to our DIR$; littlefs handle-reopen guard ported. 32-character names:
  both engines refuse them, including a STATIC whose SUB + variable names
  pass 31 (`t306_name_lengths`–`t310_static_name_too_long`). The host
  harness also reports errors raised while a program is prepared instead of
  aborting.

Exit: §2 of the survey has no open rows; compare-mode suite green.

### T3 — PicoCalc parity (survey §3.5)

Upstream now ships an official PicoCalc firmware; this batch closes the gaps
on our main hardware. Device-validated.

- [ ] Held-key table for the PicoCalc keyboard so `KEYDOWN()` works — `83fb7a5`.
  Feed it from `drivers/i2c_picocalc_kbd/`; keep `hal_keyboard_*` the single
  reader. Host test with the existing KEYDOWN test pattern (`t113_keydown_native.bas`).
- [ ] Non-blocking keyboard poll at 400 kHz with an I2C bus lock — `5a09dde`.
  Measure core-0 time before/after on device.
- [ ] Ctrl+Shift+F1/F2 → F11/F12 — `570affa`; `LEFTSEL`/`UPSEL` codes; fast
  Ctrl-C no longer yielding `c`.
- [ ] `OPTION TIMEZONE` + NTP at boot on WiFi builds — `59ffa24`.
- [ ] Faster bulk file reads in `FileIO.c` (V8), with the seek fix `1e6daf9`.
- [ ] WiFi + buffered panel on `picocalc_wifi_rp2350` (drop the mem332 stub),
  and >400 MHz via direct-mode flash writes (`a57f800`) and CYW43 PIO divider
  scaling. Larger: own sub-plan if it grows.

### T4 — Language additions (survey §3.1)

Each in both engines.

- [ ] `DO UNTIL … LOOP` (interp half done in T2)
- [ ] Single-element dimensions — `d2a22dc`. Note: `BOUND()` on a missing
  dimension then raises an error instead of returning 0.
- [ ] Whole-array assignment — `45579d1`
- [ ] Array-returning functions — `9ca920a`
- [ ] `MM.ERRLINE` — `7266eb8`; `BASE$` ; `MATH CLAMP` — `2310038`
- [ ] `-2^2 = -4` — `ad6d52f` (**decision needed**: behaviour change for
  existing programs)
- [ ] `LOAD f$ [,C] [,R]` — `c9da246`
- [ ] `LIBRARY LOAD` (multi-file, hash, READ falls through to library DATA,
  FLASH ERASE in a program) — `19b376b`. Needs flash-HAL work on host/esp32/pc386.
- [ ] Small: `OPTION PICOMITE` no-op, `/* */` load-time check, `MAX3D` 32.
- [ ] `OPTION SYMBOLS OFF` accepted as a no-op with upstream's rules: on its
  own line at the top (only blank lines, comments and `LIBRARY LOAD` before
  it); `Invalid at command prompt`; `Must be at the top of the program`. Our
  interpreter builds no symbol tables, so there is nothing to switch off
  (survey §3.6).

### T5 — Editor and console (survey §3.2)

- [ ] Long-line editing without splitting (largest PicoCalc usability gain)
- [ ] `LIST` scroll back/forward; Beautify
- [ ] `HELP` with upstream's generated `help.txt`/`helpmin.txt`/`helptiny.txt`
  (`docs/HELP_File_Format.md`); ship them with the web demos' `/sd/`
- [ ] Print Screen / Ctrl-\ and `SAVE PNG` (+ RLE `SAVE IMAGE`) — `dfffe2a`,
  `cd8582c`, `ec6fd02`. On WASM, trigger a browser download.
- [ ] `OPTION DISK SAVE/LOAD` as a text diff from defaults
- [ ] `FM` file manager — large; sub-plan first. Upstream `Editor.c` is 9.5k
  lines against our 1.8k, so expect a re-implementation guided by
  `docs/FM_User_Manual.md` rather than a transplant.

### T6 — Games, graphics and sound (survey §3.3, §3.4)

All portable; all must run on host and WASM.

- [ ] `FRAMEBUFFER WARPH/WARPV` — `cb59e5e`; `AFFINE/SPAN` — `125d09a`.
  Port `graphics/Warp.c` core (has a host-test mode) into `shared/gfx/`.
- [ ] `PLAY BBC SOUND` / `ENVELOPE` — `e8fbb78` (`io/AudioBBC.c`) on the audio
  HAL. Device-validate on PicoCalc audio.
- [ ] `PLAY MODSAMPLE` rate/pan/LOOP/CHANGE/STOP — `264ccde`; 5 ms fade on
  stop — `67727c8`
- [ ] `TILEMAP LOAD` — `dba7552`; check against our TILEMAP GAME engine branch.
- [x] Shared `ClipRectangle` used by every driver's `DrawRectangle` — `cd31f0b`
- [ ] `GUI CURSOR` (keyboard-driven GUI on the touchless PicoCalc), then
  `GUI LISTBOX`/`SLIDER`, `CLICK()` — `4df7e48`
- [ ] Turtle, Raycaster, Bezier/Star/Fill/Bitstream/Mandelbrot — by demand

### T7 — Interpreter performance and VM parity tooling (survey §3.6)

**Superseded in detail by [`compiler-update-plan.md`](compiler-update-plan.md)**
(Phases 2–7), which sequences these items with the VM work. The list below is
kept as the summary.

- [ ] Interrupt sources signal readiness instead of being polled every
  statement — `6c6fdd8` (+ `0227df6`). Needs T0's tick timer. Benchmark
  with SETTICK armed.
- [ ] SUB/label/line-number index (also speeds our bridge's `FindSubFun`)
- [ ] Locals on a stack (SUB calls 12–55% faster upstream)
- [ ] Variables in the heap (~20 KB more heap on RP2040) — design review first;
  touches the VM's variable-slot assumptions
- [ ] A device-side SHADOW mode for FRUN: run each VM statement's results
  against the interpreter and stop at the first difference. Our compare mode
  only exists on host.

### T8 — Large, decision-gated (survey §3.6)

Not started without an explicit go-ahead; each gets its own plan doc.

- [ ] **App loader**, ABI-compatible with upstream's MIT `loader/pmimg.h`, behind
  a HAL, on PicoCalc RP2350 + PSRAM — runs upstream's Doom, NES, MicroPython,
  curl, etc. Estimated 3–5 weeks. Depends on T3's buffered panel + held-key table.
- [ ] SQL on host/WASM via native SQLite behind `sqlmod.h` (cheap there; device
  needs the loader).
- [ ] ZMODEM SEND/RECEIVE.
- [ ] CSUB CallTable parity with `PicoCFunctions.h` v2.3.0 (only if CSUB
  binary compatibility with upstream is a goal; enables mmb2csub output).

## Not porting

- **Threads** — stackful, per-target assembly, and conflicts with the VM's own
  frames; our `background-tasks-plan.md` is the concurrency direction.
- **Upstream's Route B compiler** — FRUN is our compiler; borrow its ideas (T7).
- **Save-time symbol storage** — changes the program-memory format across all
  ports and gives FRUN nothing; parity via the `OPTION SYMBOLS OFF` no-op in T4.
- SDIO 4-bit SD (PicoCalc's card is wired for SPI), Bluetooth, USB CDC host,
  TinyUSB 0.21 rework, cameras, STEPPER/TMC22xx, ONESHOT, MEMORY SHARE, PC3 /
  Pico Computer 2 / Olimex boards, OPTION RADIO, I2CLCD, VGA222, PicoMiteMIN,
  720x576 HDMI, PSRAM image slots, FRAMEBUFFER MERGE layer 2.
- Upstream's flash-layout / option magic-key resets — our layout is our own.

These are revisited only on a concrete user request.

## Open decisions (Josh)

1. **Branching:** fixes straight to `main` via PRs, features on `trueup/<batch>`
   branches (proposed above), or keep the old all-on-`catchup-integration` rule?
2. **`-2^2 = -4`:** adopt upstream's precedence (breaks programs relying on 4)
   or keep ours?
3. **T8 loader:** worth the 3–5 weeks for Doom/NES/MicroPython on PicoCalc?
4. **CSUB ABI:** do we care about running upstream-built CSUBs / mmb2csub output?
5. **T3 WiFi buffered build:** add it as a new variant, or fold into
   `picocalc_wifi_rp2350`? (Interacts with the build-variant rationalization.)

## Tracking

Tick boxes in this file as items land, with the commit hash. When upstream
tags a new release, `git fetch picomite`, read its release notes' "Fixed"
and "New" sections, and append new rows to the survey and items here.
