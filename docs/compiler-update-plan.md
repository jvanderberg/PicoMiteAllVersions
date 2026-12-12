# Compiler update plan (FRUN VM)

Make our bytecode compiler + VM the engine behind plain `RUN`, selected with
upstream's `OPTION COMPILE ON | OFF`, behaving like the interpreter, and never
refusing a program the interpreter would run. Get there by first bringing the
interpreter up to upstream's fixed and redesigned core, then rebuilding the
VM's bridge on top of it, then adding per-statement fallback.

- **Baseline:** our `main` at `603391f`; upstream `UKTailwind/PicoMite` at
  `105ffce` (V8.00.00RC1).
- **Related:** [`upstream-trueup-plan.md`](upstream-trueup-plan.md) (this plan
  owns its T7 item and every VM row of its survey),
  [`upstream-trueup/survey.md`](upstream-trueup/survey.md) (bug IDs M*, W*, V*),
  [`bridge-restoration-plan.md`](bridge-restoration-plan.md) (the bridge mandate this plan builds on).

## Decision: keep FRUN, adopt Route B's principles

We do not port upstream's compiler (Route B, `core/Stream.c` 5.8k lines +
`core/Symbols.c` 1k). It is RP2350-only by design (compiled code ran 29%
slower than text on the RP2040), depends on save-time symbols (a token-format
change) and on upstream's V7 interpreter internals, and is `#ifdef`-gated
throughout. On upstream's own benchmark kernels our VM is 7.7–12.5× faster
than our interpreter on host (survey §3.6); Route B reports 1.4–5.2× on device.

What Route B gets right, and this plan adopts:

1. **Never refuse a program.** A statement the compiler can't take runs on
   the interpreter; the rest stays compiled.
2. **Interpreter fidelity.** Errors, line numbers, `ON ERROR`, interrupts,
   TRACE and `CHAIN` behave as under `RUN`.
3. **SHADOW.** A device-side mode that checks compiled results against the interpreter.
4. **Coverage reporting.** `MM.INFO(COMPILE)` says how much of a run was compiled, and why the rest wasn't.
5. **`OPTION COMPILE`** as the user-facing switch.

## Where the VM stands (2026-12-07)

The VM keeps its own storage: `vm->globals[]`, `vm->arrays[]`, flat frames in
`vm->locals[]`, by-ref cells in `local_ref_val[]` (`bytecode.h:923-961`). Its
bridge to the interpreter (`runtime/vm/bc_bridge.c`) syncs state around each
bridged statement (`bc_bridge_call_cmd`, 647-716).

- **Globals:** numbers and strings are copied in and out. Arrays and structs are aliased.
- **Rebinding passes:** first-time DIM, REDIM and structs.
- **Locals:** only the top frame's locals are recreated as interpreter LOCALs.

Confirmed gaps, in addition to survey §2.3 (V1–V11):

| # | Gap | Where |
|---|---|---|
| C1 | **Interrupts don't run under FRUN.** `check_interrupt()` gives up while `CurrentLinePtr == NULL` (`MM_Misc.c:2916`), and the VM never sets it outside a bridge. If one did fire, its `nextstmt` / `InterruptReturn` is ignored (`bc_vm.c:657, 5301`), which would block every later interrupt. | `bc_vm.c`, `MM_Misc.c` |
| C2 | Local strings are corrupted after a bridged statement: they are left pointing into the 4-entry `str_temp` ring (`bc_bridge.c:570-573`). | `bc_bridge.c` |
| C3 | By-ref parameters read the wrong cell in a bridged statement: `locals[slot]` instead of `local_ref_val` (`bc_bridge.c:531-536`). | `bc_bridge.c` |
| C4 | Local arrays are not synced back, so a bridged REDIM of one is not rebound (`bc_bridge.c:561`). | `bc_bridge.c` |
| C5 | `ON ERROR SKIP` semantics differ. The VM counts SKIP down only on a bridge or an error, not per statement. On an error it resumes at the faulting op with the operand stack intact (`x=5+1/a` gives 6, interpreter 0). | `bc_vm.c:1963-1966`, `bc_bridge.c:697` |
| C6 | Bridged functions have no `setjmp(ErrNext)` guard (`bc_bridge.c:742-835`), and `POP_S` is unchecked (`bc_vm.c:1689`). Under SKIP, `sp` goes to -2 and the next push writes over `vm->pc`. This is the cause of V2. | `bc_bridge.c`, `bc_vm.c` |
| C7 | `MM.*` names (`MM.ErrMsg$`, `MM.Ver`, …) compile as ordinary variables. The interpreter's tokeniser rewrites them to MM.INFO codes (`MMBasic.c:1451-1458`); `bc_source.c` only special-cases HRES/VRES. This is the cause of V1. | `bc_source.c:1582-1626` |
| C8 | Multi-typed bridged functions (`Eval(`, `MM.Info(`) are always typed as string (`bc_source.c:2199`). `Print Eval("1+1")` prints blank. | `bc_source.c` |
| C9 | TRACE bridges but prints no line numbers. | `bc_vm.c` |
| C10 | A bridged command that changes control flow has no effect: `nextstmt` is discarded (`bc_bridge.c:659, 725`). | `bc_bridge.c` |
| C11 | `VAL("&HFF")` gives 0 in the VM, which uses `strtod` (`bc_vm.c:3869`); the interpreter gives 255. | `bc_vm.c` |
| C12 | Every compile error aborts the whole compile: 266 sites in `bc_source.c` plus 10 in `bc_compiler_core.c`, first error wins (`bc_compiler_internal.h:42-50`). | `bc_source.c` |
| C13 | The bridge keeps a second tokenised copy of the program (`bc_bridge.c:897`), and every bridge walks every slot plus `MAXVARS` per array/struct. Too slow if many statements fall back. | `bc_bridge.c` |
| C14 | The line map takes one entry per code line and is a fixed table: 1024 entries on RP2350, ESP32-S3, pc386 and every host build, 512 on RP2040 and the CYD. A program with more code lines doesn't compile. Upstream's anchor `solar_eclipse.bas` stops at line 1994 with "Too many line map entries". | `bc_compiler_core.c:464`, `ports/bc_tables_*.h` |
| C15 | `LENGTH` on a string scalar (`DIM s$ LENGTH 3`) is not enforced: the VM stores longer strings where the interpreter raises "String too long". Every VM path that writes a string variable needs the check (assignment, INPUT, READ, by-ref parameters, MID$, INC, SWAP). | `bc_vm.c`, `bc_source.c` |
| C16 | `LOCAL … LENGTH n` (arrays and scalars) does not compile. | `bc_source.c` (`source_compile_local`) |
| C17 | VM runtime errors use their own wording: "Division by zero" (interpreter: "Divide by zero"), "Array index out of bounds" ("Index out of bounds"; a negative index is "Dimensions", a wrong subscript count "Array dimensions"), "SQR of negative number" / "LOG of non-positive number" ("Negative argument"; `LOG(0)` is "Divide by zero"), "RETURN without GOSUB" ("Nothing to return to"), "STRING$ count out of range" ("300 is invalid (valid is 0 to 255)"), "Call stack overflow" ("Too many nested SUB/FUN", reported on the SUB line). | `bc_vm.c`, `vm_sys_*.c` |
| C18 | The VM skips argument range checks the interpreter makes: `MID$` start 0 or negative length, `LEFT$`/`RIGHT$` negative count, `CHR$(300)`, `FIELD$` index 0, `CINT` overflow ("Number too large"), too many arguments to a FUNCTION ("Argument list"). | `bc_vm.c`, `bc_source.c` |
| C19 | Errors that behave differently: READ of a string into a number ("Expected a number", reported on the DATA line); `FOR … STEP 0` (the VM raises an error, the interpreter loops). | `bc_vm.c` |
| C20 | VM file commands resolve paths with their own code instead of the interpreter's: a name longer than the path buffer is silently cut short (and a different file opened), errors are "File error" where the interpreter names the fault ("Could not find the path", "Filename > n characters"), and CHDIR stores the path without its drive. | `vm_sys_file.c` |
| C21 | One name, one type: the interpreter stores a name without its suffix, so `X` and `X%` are the same variable and declaring the second is "Different type already declared". The VM keys its slots by the name with its suffix and makes two variables, which the bridge's by-name sync cannot represent. | `bc_compiler_core.c` slots and locals, `bc_bridge.c` sync |
| C22 | The VM keeps its own table of open files (`vm_files`), so a file function it bridges (`INPUT$(n, #f)`) runs in the interpreter, which finds the file closed: "File number is not open". | `vm_sys_file.c`, `bc_bridge.c` |

Constraints:
- **RP2040 compile tables:** 16 KB code, 128 slots, 64 SUBs (`ports/bc_tables_rp2040.h`), against a 128 KB heap. FRUN together with FASTGFX already doesn't fit.
- **esp32_cyd tables** are smaller: 10 KB code, 64 slots.
- **pc386** is at the 1.44 MB floppy limit, with `bc_source.c`/`bc_vm.c` already built `-Os`.
- **Ports that link the VM:** 10 RP2040/RP2350 ports, esp32_s3, esp32_cyd, host_native, host_wasm, mmbasic_stdio, mmbasic_ansi and pc386.
- **Stale docs:** `vm-architecture.md` and `vm-cutover-plan.md` still say "no bridge", and `vm-command-coverage.md` lists bridged commands as unimplemented.

## Rules for every phase

- Default `./run_tests.sh` (compare mode) green at every commit;
  `tools/validate_all.sh` green at the end of each phase. New shared sources
  are mirrored into the `mmbasic_stdio` / `mmbasic_ansi` Makefiles.
- Every behaviour change gets a compare-mode test that asserts the expected
  value in BASIC, so a bug shared by both engines still fails.
- Interpreter changes are ported from upstream commits and cited in the
  commit message. A transplanted function keeps every branch.
- HAL standard: no new `#if` on target or port-config macros in core,
  shared or runtime. Port differences go behind hooks.
- Device-facing phases are validated on PicoCalc RP2040 + RP2350 hardware,
  once Josh confirms the boards are free.
- After each phase that touches the VM, measure upstream's benchmark kernels
  and the existing VM benchmarks on host and device, and record the numbers
  here. A slowdown over 5% needs a reason in the commit.

## Phase 0 — Measurement and test infrastructure

Nothing else can be judged without these.

- [x] **Host tick timer.** `SETTICK` counters advance from the shared
  `mmbasic_runtime_advance_tick_timers()`, called from `host_time.c` (host,
  WASM, stdio, ansi) and `esp32_runtime_service()` (ESP32-S3, CYD).
  `cmd_settick`, `GetIntAddress` and the SETTICK / ON KEY / MATH PID dispatch
  moved to shared code, so those interrupts work on every port that uses
  `runtime_interrupt.c`. Before this they never fired there. Tests:
  `t259_settick`, `t260_on_error_interrupt`, `t261_math_pid_interval`
  (interpreter-only until C1).
- [x] `run_tests.sh` reports signal exits (segfault, abort) as failures with
  the signal name.
- [x] **Fidelity corpus** `ports/host_native/tests/fidelity/`, run by
  `run_fidelity_tests.sh` and gated in `validate_all.sh`. Each test carries
  `GAP:` / `STATUS: open|fixed` / `FIX:` headers; the runner fails when a
  fixed test fails or an open test passes. 27 tests cover C1–C3, C5–C9, C11,
  C15–C22 and V1, V3–V11 (V2 inside C6). The corpus README explains why C4, C10, C12
  and C13 have no test yet.
- [x] **Benchmark harness** `ports/host_native/run_benchmarks.sh` over
  upstream's kernels, vendored unchanged in `demos/bench/upstream/`, and our
  `sieve` / `sieveasm`. Host-only edits are confined to code outside the
  timed regions and listed in the script. Baseline below.
- [x] Run the same kernels on an RP2350 with `RUN` and `FRUN` for a
  like-for-like comparison with upstream's published Route B figures:
  [Device results](#device-results-2026-12-11-rp2350b-336-mhz) below.
- [ ] The same on an RP2040.
- [x] Reconcile the stale VM docs: `vm-architecture.md` and
  `vm-cutover-plan.md` carry a superseded banner; `vm-command-coverage.md` is
  generated by `tools/vm_command_coverage.sh` (79 native, 92 bridged, 4 mixed
  of 175 command-table rows on host).

### Host baseline (2026-12-07, `73fc768` plus the Phase 0 changes, Apple M4 Pro, `mmbasic_test -O0`, best of 3)

From `run_benchmarks.sh`. Micro rows are µs per statement; the last column
is how many times faster the VM is.

| Kernel / measure | Interp | VM | I/VM |
|---|---:|---:|---:|
| bench_micro `a%=a%+1` | 0.314 | 0.0152 | 20.7 |
| bench_micro `fx=fx*1.000001+0.5` | 0.398 | 0.0230 | 17.3 |
| bench_micro `y%=arr%(i% AND 1023)` | 0.519 | 0.0355 | 14.6 |
| bench_micro `st$=t$+u$` | 0.398 | 0.0430 | 9.3 |
| bench_micro call SUB, no arguments | 0.642 | 0.0248 | 25.9 |
| bench_micro call SUB, 6 params + 4 LOCALs | 2.579 | 0.228 | 11.3 |
| bench_micro call SUB creating 3 LOCAL arrays | 2.398 | 3.286 | **0.73** |
| bench_micro `y%=FUNCTION f%(a%,b%)` | 1.531 | 0.130 | 11.8 |
| bench_micro GOSUB/RETURN | 5.161 | 0.0100 | 519 |
| bench_micro SELECT, 8 arms, last matches | 0.933 | 0.158 | 5.9 |
| bench_subs0 call S0 | 0.623 | 0.0236 | 26.4 |
| julia_interp, ms per 240×180 render | 1456 | 117.7 | 12.4 |
| knivd_fixed, µs per outer pass | 365.3 | — V8 (`STR$(f,6,6)`) | — |
| solar_eclipse, ms total | 550.9 | — C14 (line map) | — |
| sieve (ours), ms | 17.8 | 1.24 | 14.3 |

The interpreter reproduces `solar_eclipse`'s golden Julian days
(2451904.14541560, .19690359, .25420764). GOSUB is slow in the interpreter
because it searches for the label on every call; 4.5's label index
addresses that.

### Device results (2026-12-11, RP2350B, 336 MHz)

The DVIWIFI build (`4b90e26`) on a Pico Stretch RP2350B board at 336 MHz and
1.30 V, PSRAM fitted, WiFi joined. Each kernel ran three ways: RUN under
OPTION COMPILE OFF (interpreted), RUN under OPTION COMPILE ON (compiled),
and FRUN with no file name. FRUN times match compiled RUN to within 1%, so
one column covers both. Figures are the better of two passes. Compiled
figures repeat to a cycle or two between passes. Interpreted ones vary by
up to 5%, and julia and knivd compiled by up to 10%, from flash cache
effects of a rebuilt image.

Statement costs are in CPU cycles (µs × MHz), net of the loop, as upstream
measures them. Upstream's Route B figures are from its
*Interpreter_RouteB_VM_Review* (PicoMiteHDMIWEB RP2350B, V7.0.00b4,
378 MHz, compiled). Our statements and theirs are close but not identical:
ours use `%` integers, and our array index includes an `AND`.

| Statement | Interp | Compiled | Route B |
|---|---:|---:|---:|
| `a%=b%` / `x = j` | 2509 | 80 | 209 |
| `a%=a%+1` / `x = x + 1` | 2955 | 150 | 241 |
| empty FOR…NEXT iteration | 1404 | 129 | 281 |
| `y%=arr%(i% AND 1023)` / `x = a(j)` | 5144 | 297 | 297 |
| `y%=arr2%(i% AND 31,7)` / `x = b(k, j)` | 5547 | 373 | 473 |
| `IF i% AND 1 THEN a%=1 ELSE a%=2` / `If x < 0 Then y = 1` | 7365 | 217 | 313 |
| SUB call, no parameters, empty body | 5926 | 219 | 1197 |
| `y%=F0%()`, FUNCTION, no parameters | 9997 | 631 | — |
| `y%=f%(a%,b%)`, FUNCTION, two parameters | 15155 | 1298 | 3918 (one) |
| SUB call, 6 parameters + 4 LOCALs | 27212 | 2700 | 3727 (3 params) |
| GOSUB/RETURN | 3009 | 114 | — |

| Program | Interp | Compiled | Interp ÷ compiled |
|---|---:|---:|---:|
| julia_interp, s per 240×180 render | 50.0 | 4.10 | 12.2 |
| knivd_fixed, ms per outer pass | 15.75 | 7.96 | 2.0 |
| sieve (ours), ms | 538 | 49.9 | 10.8 |
| sieveasm (ours, `'!ASM` inner loop), ms | VM only | 9 | 60 vs interpreted sieve |

`MM.INFO(COMPILE)` reports 79–96% of each program compiled. The first
statement it names as not compiled is an OPTION, DIM or MM.INFO line.

Compared with Route B:

- **Per statement**, compiled code costs 0.4–1.0× what Route B's does:
  plain statements about half as much, and a 1-D array element the same.
  Calls show the widest gap, 0.2–0.7×; an empty SUB call is 219 cycles
  against 1197. Route B makes
  every parameter and LOCAL with `findvar` (about 840 and 1350 cycles each),
  and the called routine binds its variables again on every call.
- **Whole programs** run 2.0–12.2× faster compiled. Route B reports
  1.4–5.2×. julia's 12.2× matches the 11.7× of upstream's G3 wordcode
  prototype on julia's inner loop alone, which upstream calls an upper bound
  for Route B.
- knivd is bound by SIN, LOG, TAN and `STR$`, which cost the same in either
  engine, so it gains only 2×.
- Interpreted, an assignment costs about 2500 cycles here (7.5 µs). Upstream
  quotes about 6 µs per assignment on the PC3, with the clock not recorded,
  so the figure cannot be compared closely.

## Phase 1 — `OPTION COMPILE` and `RUN` (done)

**Decided 2026-12-07: code this early.** It landed right after Phase 0, with
**whole-program fallback**: if the program doesn't compile, RUN runs it
interpreted and `MM.INFO(COMPILE)` says why. Every later phase widens what
compiles; Phase 7 replaces whole-program fallback with per-statement
fallback. Until Phase 5 made interrupts work in the VM (C1), a program that
armed an interrupt also ran interpreted. The default is **OFF**.

- [x] **Option storage:** `Option.Compile` takes one byte of the old `spare3[3]` (`FileIO.h:194`), so the layout doesn't change and nobody's options reset; OPTIONS.INI carries it as `Compile`. Values ON / OFF, default OFF; SHADOW is rejected with an error until Phase 8. Accepted in a program as well as at the prompt, as upstream; it saves only when the value changes. `OPTION LIST` shows `OPTION COMPILE ON` on every port (`option_print_common()`). On builds without the VM the option is accepted and RUN stays interpreted.
- [x] **The `do_run()` hook** (`Commands.c`), after `PrepareProgram()`: `bc_run_compiled_program()` lists the program with `llist()`, one text line per program line, compiles it, and runs it on the VM against the `ProgMemory` and `subfun[]` that RUN already prepared, with no second tokenised copy. This covers `RUN`, `RUN "file"`, AUTORUN and the editor. From the prompt the command line then ends as at the end of a program; from a running program, control returns to the prompt.
- [x] **Library:** run interpreted, reason `library in use`.
- [x] **Whole-program fallback** (until Phase 7): RUN interprets the program, silently, when it uses a library, fails to compile, or runs out of memory compiling. (A program that armed an interrupt also fell back until Phase 5.)
- [x] **`MM.INFO(COMPILE)`** returns `OFF`, `ON` (nothing run yet), `VM`, or `TEXT: <reason>` (`compile error at line N: …`, `library in use`, `not enough memory to compile`, …) on all four `fun_info` implementations, and from compiled code. The `n% compiled` figure comes with Phase 7's coverage counters.
- [x] Bare `FRUN` (no file) compiles the program in memory; `FRUN "file"` is unchanged.
- [ ] **Optional:** cache the compiled program keyed by a CRC of program + library, as upstream does, if compile time on device is noticeable. Measure first.
- [x] Host tests: compare mode runs a third leg, `RUN` under `OPTION COMPILE ON` (`mmbasic_test --run-compiled` runs it alone), and checks its output against the interpreter's. `run_tests.sh` reports how many tests ran on the VM. `run_compile_option_tests.sh` (gated in `validate_all.sh`) covers the option, OPTION LIST, each fallback reason, MM.INFO(COMPILE) and bare FRUN. Scripted host runs no longer read or write `options.ini`, so one test's OPTION settings can't reach another.

The new leg exposed VM bugs, fixed with this phase:

- A string array with `LENGTH` (`DIM s$(4) LENGTH 5`) crashed the VM: it indexed the interpreter's packed `LENGTH+1`-byte elements at 256 bytes each. `BCArray.str_stride` carries the declared stride, and stores check the length (`t264`, `t265`).
- Every `OPTION` statement except ESCAPE compiled to nothing. They now also run in the interpreter, so OPTION LIST prints and the runtime settings take effect. The bridge mirrors VM variables into the interpreter's table with OPTION EXPLICIT suspended, since the VM declared them.
- VM arrays ignored `OPTION BASE`; indexing, DIM sizing, bridge adoption and the `'!FAST` register loop now honour it (`t266`, `t267`).
- VM trig ignored `OPTION ANGLE`, used `asin`/`acos` without the range check, and computed `ATAN2` in double. The interpreter's functions became shared cores (`mm_sin`, `mm_cos`, `mm_tan`, `mm_atn`, `mm_atan2`, `mm_asin`, `mm_acos` in `Functions.c`) that both engines call (`t268`). This also stops `SIN`/`COS`/`TAN` evaluating their argument twice in degrees mode.
- `MM.INFO(COMPILE)` compiles; the other non-numeric `MM.INFO` keys are still V7.
- A runtime error in a program the VM runs is reported as the interpreter
  reports it: `[n] statement` from the program in memory, then `Error : …`,
  with no `[VM line n]` tag or VM state dump (`bc_vm_error_line_ptr()`).
  The compare harness's `EXPECT_ERROR_LINE:` header checks the line in the
  interpreter and compiled-RUN legs. The messages themselves are C17–C20.

## Phase 2 — Interpreter bug fixes (done)

The VM delegates to the interpreter for every bridged statement, so
interpreter bugs are VM bugs too. This phase is `upstream-trueup-plan.md` T1
(memory safety, M1–M17) and the interpreter half of T2 (W1–W18), plus three
more upstream fixes found in this pass:

- [x] `CountLines` uses `p[0]` where it should use `p[1]` (`MMBasic.c:2419`). Upstream `1a999a3`. Test `t270_error_line_after_label` (a one-letter label put errors on the wrong line).
- [x] The IRETURN stub `static char rti[2]` has no room for its terminator (`MM_Misc.c:2735`). Upstream `fc1ca32`. The shared-runtime ports' `[3]` stubs are `[4]` too.
- [x] The I2C slave ready bits are cleared with a non-atomic `&= ~` (`drivers/i2c_bus/I2C.c:101-116`) while interrupt handlers set them. Upstream `0227df6`. `hal_i2c_slave_status_clear()`: interrupts masked on RP, atomic read-modify-writes on both sides on the dual-core ESP32-S3.

Exit: survey §2.1 and §2.2 have no open rows.

## Phase 3 — VM fidelity

Make what the VM already compiles behave exactly like the interpreter.
Independent of fallback and of Phase 4, and shippable on its own. The two
items that touch code Phase 4 rewrites (bridged locals, interrupts) are
Phase 5.

- [x] **Error state:**
  - Compile `MM.*` names to their MM.INFO codes, as the tokeniser does (C7). This fixes V1.
  - `ON ERROR SKIP` counts down once per statement and resumes at the next statement with the operand stack reset, exactly as the interpreter does (C5). **Decided:** no compatibility constraint from existing FRUN behaviour.
  - Guard bridged functions with `setjmp(ErrNext)`, check stack underflow, and restore registers and sync on the error path (C6). This fixes V2.
  - Done. A bridged local or by-reference parameter is the VM's own cell while the bridged statement runs (C2, C3, listed under Phase 5, are fixed with it).
- [x] **Typed bridged functions** (C8): a bridged function that chooses its result type at run time is typed from its sub-function keyword (`MATH`, `STR2BIN`, `SPRITE`, `GPS`), the called function (`CALL("name")`) or the assignment target (`EVAL`, `CALL`); the bridge converts an integer or float result to the compiled type. `CHOICE` compiles natively and evaluates only the selected value. Tests `t272_runtime_typed_functions`, fidelity `c08`.
- [x] **Bridged MM.INFO and STR$:** all `MM.INFO(` forms by bridging (V7) and `STR$(x, m, n)` (V8). Each MM.INFO key is typed (string, float or integer); `MM.INFO(LINE)` compiles to the current line. Tests `t322`, `t323`.
- [x] **TRACE** prints line numbers in the VM (C9), and `TRACE LIST` lists the last lines run. The disassembler is host-only. Test `t321`.
- [x] **Runtime errors as the interpreter raises them:** the interpreter's wording (C17), its argument range checks (C18), READ / `STEP 0` behaviour (C19), and file paths and file errors through the interpreter's path code (C20), with one table of open files that bridged file functions see (C22). LENGTH on string scalars (C15) and `LOCAL … LENGTH` (C16).
  - A program run from a file reports errors against the file's own lines (the loader keeps blank lines). The VM's PRINT # and LINE INPUT # use the interpreter's file table; OPEN, CLOSE, SEEK, DRIVE, KILL, MKDIR, CHDIR, RMDIR, RENAME and COPY are bridged. Tests `t320`, `t326`.
  - A string variable's LENGTH holds in every VM path that writes it: assignment, READ, LINE INPUT #, string INC, by-reference parameters (the parameter takes its argument's length), and bridged statements (INPUT, MID$) through the interpreter's variable size. `LOCAL … LENGTH n` compiles for scalars and arrays, before or after the AS clause, with n checked as 1 to 255. The interpreter's READ checks the length before it copies the item; DATA in the VM follows OPTION ESCAPE. A SUB's local arrays and strings keep their contents across bridged statements. Tests `t327`, `t328`.
- [x] **Remaining VM rows from the true-up survey:** whole-array copy (V3), integer `^` with a variable exponent (V10: the interpreter's result type follows the exponent's sign at run time), and `PRINT #n` counting `TAB()` and `POS` from the file's own column (V11). For V10 the compiler types `integer ^ integer` as a number decided at run time; arithmetic, comparison, PRINT, STR$ and assignment keep it. A float result of +infinity is "Overflow" for `+`, `*`, `/` and `^`, as in the interpreter. Tests `t324`, `t325`, `t326`.
- [x] VM halves of W5, W7, W8 and W13: bracketed assignment commands (`MID$(`, `BYTE(`, `BIT(`, `PIN(` …) bridge instead of compiling as array assignments; `END` and the end of the program call a compiled `SUB MM.END`; `CHOICE` truthiness; `INT`, `FIX` and `CINT` return range-checked integers. Also: `MIN`/`MAX` take one or more values, integer `^` with a non-negative constant exponent is an integer, a float `^` that overflows is "Overflow". Tests `t284`, `t288`, `t289`, `t272`, `t294`–`t296`.
- [x] **Audit and test the rest:** CHAIN, RUN inside a program, `CONTINUE` after Ctrl-C, `MM.STARTUP`, `END` inside nested calls.
  - RUN and CHAIN inside a program leave the VM first. The VM unwinds, and the `RUN`, `FRUN` or `CONTINUE` that started it loads the next program and starts it from the top level, so a program that RUNs itself repeatedly does not nest. RUN starts afresh with its command line (`MM.CMDLINE$`). CHAIN keeps the variables and arrays: under `OPTION COMPILE` the chained program runs on the VM and starts with them. Under `FRUN`, RUN and CHAIN run the named file the FRUN way, and a bare `RUN` runs the same file again. Test `t331`.
  - When a program the VM runs stops or ends, its variables go to the interpreter, so the prompt sees them as after an interpreted run. An error under `FRUN` ends the command line, as it does under RUN.
  - `CONTINUE` goes on with a program the VM stopped. The VM is kept until the heap is cleared (RUN, NEW, LOAD and so on), and on CONTINUE it takes back the variables, including any changed at the prompt. After a break it goes on where the break came: the next pass of a loop, or the statement after a PAUSE or a statement handed to the interpreter. After an error it goes on with the next statement. A program compiled without statement markers (no ON ERROR SKIP/IGNORE, TRACE or EXECUTE) goes on with the next line, so the rest of a `:`-separated line after the error is skipped. Every line now starts with the linked line marker, and the unlinked one is gone. REPL tests in `run_host_shim_tests.sh`, three of them breaking a running loop through a terminal.
  - `MM.STARTUP` runs in the interpreter at boot, before any program, so it needs nothing from the VM.
  - The test harness loads the test program again before the compiled-RUN leg, as the interpreter leg's RUN or CHAIN may have replaced it.
  - Done: `END` inside nested calls runs `SUB MM.END` and stops, as in the interpreter. STATIC compiles arrays, `LENGTH` and initialisers, set up on the first call only; a STATIC is the global `SUBNAME.VAR`, as the interpreter names it, so bridged statements and the rest of the program see it. Array initialisers in DIM, LOCAL and STATIC fill every element in storage order (any number of dimensions, OPTION BASE 1), `= v` sets the first element, and a wrong number of values is "Number of initialising values". A dimension must be above OPTION BASE. The interpreter's `STATIC s$ LENGTH n = value` works. Tests `t329`, `t330`.

Exit: the fidelity tests for C5–C9, C15–C20, C22 and V1–V11 pass in compare
mode. C11 is fixed by step 4.4, C21 in Phase 6.

## Phase 4 — Upstream interpreter redesigns

These go in dependency order. Each states what it changes for the VM.
Upstream's save-time symbols (S5/S6) are **skipped**: they change the token
format across every port, need the `T_NEWLINE` skip byte we don't have, and
give FRUN nothing, since it compiles from source.

| Step | Redesign | Upstream | What it bought upstream | Effect on our VM | Size |
|---|---|---|---|---|---|
| 4.1 | **Heap search hint** in `GetMemory` **and `TryGetMemory`** (the VM's allocator). Keep the ESP32 `FreeMemory` walk-stop guard. | `b4ef437` (+ `82233c1` PSRAM) | LOCAL string/array calls 33–62% faster with a full heap | Faster VM allocation | S |
| 4.2 | **Stack check as an inline compare,** plus a low-water warning at the prompt, behind a new HAL stack-bounds function. Today `__get_MSP` returns `0xFFFFFFFF` on host, ESP32 and pc386, so stack checking is off on those ports. | `4bc9977` | 2.1–2.6% of every RP2040 workload | Applies inside bridged calls; the VM's own recursion should call it too | S |
| 4.3 | **Interrupt sources signal when ready:** `IntSignal()` from each source replaces the full scan per statement. Needs a HAL critical section and an optional edge-latch hook; a port without the hook keeps today's scan (`INT_POLL_SCAN`). | `cc801c9` (= `791bf93` + `6c6fdd8`) | Statement loops 30% faster with SETTICK armed | The VM's interrupt check becomes a cheap flag test, which is a prerequisite for C1 in Phase 5 | M (~670 lines, ~90 call sites in our HAL drivers) |
| 4.4 | **String cores** (`StrMid`, `StrInstr`, `StrVal`, …) as plain-C functions; interpreter `fun_*` and **the VM's string opcodes** both call them. | `bca6449` / `3b810e0` | No speed change; one implementation | Fixes C11 and any other VM/interpreter string mismatches by construction | S–M |
| 4.5 | **One index for SUBs, FUNCTIONs, labels and line numbers,** replacing the linear `FindSubFun` / `findlabel` / `findline` scans, the pairwise duplicate check in `PrepareProgram`, and the RP2350 `funtbl_port.c` hook. Rebuild it after RESTORE CONTEXT. | `825ade6`, `39bec4b` | GOSUB to a far label 60.5→5.7 µs on the RP2040; SUB call in a 200-SUB program 28.3→15.3 µs; RP2350 +18–20 KB heap | `bc_bridge.c:845-980` stops rebuilding `subfun[]` through the port hash hooks and makes one core call; `FindSubFun`'s signature is unchanged | M |
| 4.6 | **Locals on a stack** (F2) instead of hashing into the lower `g_vartbl`, then **each SUB's parameter list read once** (F1), then the **packed parameter blocks** (`a856559`, needs 4.5). Skip F3a (needs symbols). | `a7154a1`, `960ba97` (F1 part), `c934ce4`, `a856559` | Fixes "Too many local variables" after deep recursion; text SUB-call loops 10–11% faster | The bridge's local recreation (`bc_bridge.c:473-576`) keeps its semantics; C2–C4 are fixed after this, in Phase 5 | M |
| 4.7 | **Variable records in the heap** behind a `VREC()` accessor. The mechanical accessor commit lands first, then the storage change. Skip the PSRAM overflow (`db2353e`) at first. | `066f80b`, then `d373ce6`, `509622a`, `6f3c721`, `b833ce8`, `57b74f8` | +20–24 KB heap on the RP2040, +40–56 KB on the RP2350; RP2040 1–2% slower | **Largest bridge change:** 36 `g_vartbl` references in `bc_bridge.c` (including full-table name scans), 8 in `bc_source.c`, 4 in `bc_vm.c`, all moved to `VREC`. The VM's heap grows with the interpreter's. Prerequisite for Phase 6. | L |
| 4.8 | **DO-loop fast path:** a `var OP number` condition is resolved once when the loop starts. Take the main-branch rewrite, which uses `VREC`. | `c50b6bc` | `DO WHILE i%<100000` 1.50→0.60 s (RP2040) | None; the VM compiles DO loops itself | S |

Optional later: the IF jump table (no format change).

**Compatibility break in 4.7 (decided: accepted).** The heap variable
records change the CSUB CallTable entry at 0x60, remove `PEEK`/`POKE VARTBL`,
change the SAVE CONTEXT format, and move heap sizes. See Decisions.

Exit: benchmarks recorded after each step; RUN-mode speedups visible on device; VM unchanged or faster.

Progress:

- [x] **4.1 Heap search hint.** `GetMemory` and `TryGetMemory` share one top-down search that starts at a hint (every page above it is in use), with a one-page fast path; `GetPSMemory` keeps its own hint by the same rules. `FreeMemory` widens the hints, InitHeap and both RESTORE CONTEXT paths reset them, and a search that fails from a hint rescans from the top before giving up. Every free bumps a counter, and a search that sees it change stores no hint, on every port. `FreeMemory` stops at the first page not in use, so a stale or foreign pointer cannot clear live allocations. Test `t332`.
  - Host, best of 3, interleaved A/B: a SUB creating 3 LOCAL arrays 2.66 → 2.14 µs interpreted, 2.90–3.32 → 0.21–0.23 µs on the VM. LOCAL string + array calls with the top 80% of the heap DIMmed: 163 → 51 ms interpreted, 119 → 3 ms on the VM. Every other kernel within noise (the search is inlined into both callers; called out of line it cost knivd 3% on the VM).
  - Also fixed: `CheckI2CKeyboard`'s write-only half on I2C0 tested a `buff` it never read into, so stack garbage could be taken as a keypress.
- [x] **4.2 Stack check.** `TestStackOverflow` is inline: the address of a local against `StackWarn` (the floor + 1K), with `StackNearLimit` out of line raising "Stack overflow, at depth n, stack …, heap …" below the floor and otherwise noting the lowest stack, which the next prompt reports ("Warning: the stack came within n bytes of its limit, at depth d"). The floor comes from the new `hal/hal_stack.h` (`hal_stack_floor`, read in InitBasic): `HEAPTOP` on the Pico family, the interpreter task's stack on ESP32, `boot.S`'s stack on pc386 (now 64 KB), the thread's stack on host (pthread, with `RLIMIT_STACK` for a musl main thread; `VirtualQuery` on Windows) and WASM (`emscripten_stack_get_end`, runtime thread now 1 MB). Host, ESP32 and pc386 had no stack check before. The VM's calls do not recurse on the C stack; bridged statements go through the interpreter's checks. REPL tests run a 100 KB stack into the floor.
  - Host, interleaved A/B: whole-program kernels within noise (julia −1%, knivd +0.6% VM, sieve +0.1%).
- [x] **4.3 Interrupt sources signal when ready.** `check_interrupt` (the Pico's and the shared host/ESP32 one) tests one word, `IntReady`, in place of `InterruptUsed`: `.count` holds signals not yet scanned for (`IntSignal`, under the new `hal/hal_critical.h`; each scan consumes one), `.poll` the armed sources without a signal of their own. SETTICK signals from its clock on the millisecond it comes due (the Pico's 1 ms timer, `mmbasic_runtime_advance_tick_timers` on host and ESP32), and IRETURN signals once. Interrupt pins on the Pico are watched through the IO bank's edge latches (`hal_pin_edge_watch`, from upstream): the scan runs only when an armed pin has latched an edge. Every other source still sets the poll bit when armed (`IntPollArm`) and is scanned every statement until END, as `InterruptUsed` was; converting them to signals, and clearing the poll bit once no polled source is armed, are later work. SETTICK rejects a negative period, as upstream. pc386's own dispatcher clocks its ticks on every call and is unchanged. Test `t333` (two ticks at once; a tick due under another's handler).
  - Host: a statement loop with a SETTICK armed 166–169 → 161–162 ms, the unarmed cost (host's scan is light; the Pico's reads every armed pin).
- [x] **4.4 String cores.** `StrLeft`, `StrRight`, `StrCase`, `StrMid`, `StrChar`, `StrFill`, `StrInstr`, `StrFormat`, `StrHexOctBin` and `StrVal` (`Functions.c`, declared in `Functions.h`) take plain arguments, write into a buffer the caller owns and never call `error()`; the interpreter's `fun_*` wrappers keep the parsing and validation, and the VM's string opcodes call the same cores. `RndVal` and `TimerVal` do the same for RND and TIMER. Upstream's CallTable slots for the cores are left to the CSUB CallTable parity item in `upstream-trueup-plan.md`. Mismatches this closed:
  - VAL in the VM read every string with `strtod`, so `&H`/`&O`/`&B` gave 0 (C11) and integers lost precision past 2^53. It now returns an integer or a float as the string reads, as the interpreter does.
  - The VM accepted any INSTR start; it now takes 0–255 as the interpreter does. INSTR with a start of 0 compared the length byte in the interpreter; the core starts from the first character.
  - `STRING$(n, "")` is an error in both engines (the VM took character 0), through a new opcode `OP_STR_FILL_CHAR`.
  - The VM compiles `HEX$`/`OCT$`/`BIN$` with a width; before, the two-argument form was a compile error under FRUN.
  - The VM's TIMER on the Pico family read `readusclock()`, which pin measurement resets; it reads TIMER's own clock now.
  - The compiler reads program text as the tokeniser does: 7-bit, control characters as spaces, so a string literal holds the same bytes in both engines.
  - Test `t334`; C11's fidelity test is fixed.
  - Host, best of 3, interleaved A/B: INSTR 33 → 16 ms on the VM and 230 → 212 ms interpreted (the core finds each candidate with `memchr`); a loop of MID$, LEFT$, RIGHT$, UCASE$, INSTR, VAL, STR$ and HEX$ 97–105 → 82–86 ms on the VM, 558–565 → 534–552 ms interpreted. No single function is slower in either engine.
- [x] **4.5 Name index.** One open-addressed table in the heap (`MMBasic.c`, the `Name*`/`Line*` functions) holds every SUB, FUNCTION, CSUB and label of the library and the program, and each numbered line that a GOTO, GOSUB, RESTORE, IF or ON names by a literal number. `FindSubFun`, `findlabel`, `findline` and `findvar`'s SUB-name check look there, and walk the program as before when there is no index (no memory for it, or the heap was cleared). PrepareProgram builds it, which replaces the pairwise duplicate check; SAVE CONTEXT and RESTORE CONTEXT rebuild it, and the VM's bridge builds it for the program it tokenises. A slot is 8 bytes (12 on 64-bit hosts) and the table is at most half full. `funtbl[]`, `MAXSUBHASH`, `ports/pico_sdk_common/funtbl_port.c`, `bc_bridge_pico.c` and the port hash hooks are gone: every port has the index, so the RP2350 gets its 18 KB of `funtbl` back as RAM. Changes in behaviour, all as upstream:
  - A variable named like a SUB or FUNCTION is an error ("A sub/fun has the same name"). The old linear check stepped one byte into the token and never matched. The VM does not check this yet (fidelity C21, open, Phase 6).
  - A label defined twice is an error ("Duplicate label"), and a duplicate name or label is reported at its second definition.
  - Labels are matched without regard to case, across the library and the program together.
  - Test `t335`.
  - Host interpreter, best of 3, interleaved A/B, in a program of 100 SUBs, 100 FUNCTIONs and 100 labels: GOSUB to a label at the end 2672–2898 → 219–224 ms, GOSUB to a line at the end 3019–3050 → 210–212 ms, a FUNCTION call 884–891 → 358–361 ms, a SUB call 892–908 → 309–317 ms (200,000 calls each).
  - Flash: +2.3 KB on the RP2040 WEB build. The build-only functions are `-Os` (`MIPS16`), and the target list goes into the index as pending slots rather than through `qsort`.
  - The VM finds targets as the interpreter does. A GOTO, GOSUB or ON target that starts like a name is a label; a number is a numbered line (a line without a number is not one, where a GOTO used to reach the source line of that number); and any other expression is a line looked up when the statement runs (`OP_TARGET`, binary search of the numbered lines kept after compile). RESTORE takes a line (a number, an expression or a numeric variable), a label, or a string naming a label. A line or label the program does not have is "Line number" or "Cannot find label" when the statement runs, not a compile error, so ON ERROR SKIP can skip it. Tests `t336`, `t337`.
- [x] **4.6 Locals on a stack, and each SUB's parameters read once.**
  - The locals' part of `g_vartbl` is a stack: a local is made in the next slot up, and `g_hashlist` (now with each name's hash key) lists the live ones in the order they were made. `findvar` and `FindStructBase` find a local by walking the list down from the newest while the levels are not below the current one. `ClearVars(level)` frees the level's locals newest first, with no hashing and no blocked markers; a local left above one freed (a deeper level's, after an error) is kept by compacting the list. RESTORE CONTEXT rebuilds the stack's height. A LOCAL being made skips the global search.
  - The table is split: `MAXLOCALVARS` slots for locals (192, or half of `HAL_PORT_MAX_VARS` if that is less), then `MAXGLOBALVARS` (half of `HAL_PORT_MAX_VARS`) for the globals' hash. The most locals alive at once is 192 on every port that had more (240–384); real programs use well under that, and the RAM comes back: 48–64 slots on the RP2040 builds, 192 on the RP2350's. The top-level global search now stops with "Too many global variables" when the table is full, as the one inside a SUB did, where before it could loop.
  - `DefinedSubFun` reads a definition's parameter list on its first call, by the code that read it on every call, and keeps each parameter's text, BYVAL/BYREF, AS type and structure index, and the body's start. The layouts are packed into 1 KB heap blocks behind a table with an entry per SUB, kept, freed and forgotten with the name index; a layout made stale by a changed `subfun[]` is read again. Without memory a call reads its definition into temporary memory as before. Upstream's symbol fast paths (F3a) are skipped with the symbols.
  - Tests `t338` (repeated deep recursion, shadowing, string and array locals freed, errors ignored inside a SUB with locals), `t339` (every parameter form; sixty SUBs with long parameter names). Definition errors ("Variable type", "Argument list", BYREF/BYVAL errors) match the previous build.
  - Host interpreter, best of 3, interleaved A/B: recursion with a local 116–119 → 97–98 ms, a FUNCTION with 3 parameters 215–219 → 203–207 ms, a SUB with 2 parameters 147–148 → 141–154, a SUB making 4 LOCALs 259–264 → 260–265 (within noise). VM unchanged.
- [x] **4.7 Variable records in the heap.**
  - Every record is reached through `VREC(i)` (622 sites); every device build's text was unchanged by that step.
  - `VREC(i)` is `g_slotrec[i]`, one record pointer per variable number, and every record is in the SRAM heap (`GetSRAMMemory`, never PSRAM) in chunks of 32. A global takes a record when it is made: an erased global's (a free list linked through the name), else the next in the chunks, else a new chunk. A chunk of local slots gets its records the first time the local stack reaches it and keeps them for the run. A free or blocked slot points at a shared placeholder record, so probes and the bridge's name scans read every slot as before. CLEAR keeps the chunks and hands their records out again (IR, KEYPAD, PLAY STREAM and TCP STREAM may still write to a global's value); InitHeap forgets them. RUN seeds one chunk of each.
  - A short string kept in its own record (`val.s == &dims[1]`, `VAR_INLINE_STR`) is never freed: ClearVars (both paths), ERASE, REDIM's erase, STATIC, CONST, a SUB's string argument, a FUNCTION's string result, MEMORY and the bridge's static and by-reference locals.
  - Compatibility break, as decided: SAVE/RESTORE CONTEXT keep `g_slotrec` and the chunk state in place of the table; CSUB CallTable 0x60 is `g_slotrec` (`PicoCFunctions.h`); `PEEK`/`POKE VARTBL` stop with an error naming `PEEK(VARHEADER)`; MEMORY counts the chunks under Variables, not General, and skips blocked slots.
  - Every device heap takes the RAM the table left, in whole 4 KB steps: +32 KB on the RP2350 builds, +20 KB on the RP2040 builds and the ESP32-S3, +12 KB on the CYD. `MAX_PROG_SIZE` is pinned at each port's old heap size, so the flash layout and the A: drive do not move. bss is 1.6–2.7 KB lower on every variant.
  - Test `t340`.
  - Host, two interleaved A/B runs: solar_eclipse 552–556 → 565–568 ms interpreted (+2.3%, the record's extra pointer); julia 136.6 → 131.0 ms on the VM; everything else within noise.
  - A command that keeps a pointer to its variable past the statement refuses a LOCAL ("Must be a global variable", `RequireGlobal`): IR, KEYPAD (both forms, the map and the variable), PLAY LOAD SOUND, PLAY ARRAY, PLAY STREAM, PIO DMA RX and TX, ADC RUN, ADC START with an interrupt, MATH PID INIT and WEB TCP CLIENT STREAM. A parameter or STATIC pointing at a global's data passes. PLAY ARRAY checks everything before it changes the arrays or positions of a sound already playing. WEB TCP CLIENT REQUEST is synchronous on every port here, so it needs no change. GUI LISTBOX is not in this tree. Test `t341`.
- [x] **4.8 DO-loop fast path.** A DO or LOOP WHILE/UNTIL condition of the form `var OP number` or `number OP var` (a numeric scalar, one of `< > <= >= = <>`) is resolved once to a pointer at the variable's value (`DoFastCompile`/`DoFastTest`, `Commands.c`): a DO condition when the DO starts, a LOOP condition at its first LOOP, so errors come where they did. The number is read by the evaluator and the compare is the evaluator's. ERASE turns the fast path off for its variable, and a LOCAL made at the loop's level turns it off for conditions on a global, since the local may hide it. LOOP still checks for extra text.
  - The evaluator's integer compare took the difference, which overflows for values far apart (`-2^62 < 2^62` was false). It compares by sign now, as the VM does.
  - The VM resolves a name where it is compiled, so a use of a global before a LOCAL of that name, which runs again after the LOCAL (in a loop open at the LOCAL, or after a label or numbered line in the SUB), read the global where the interpreter reads the local. The compiler refuses such a SUB ("LOCAL x hides used global"), so OPTION COMPILE runs the program interpreted.
  - Tests `t342`, `t343`, `tests/unsupported/u001`.
  - Host interpreter, three interleaved A/B runs: `DO WHILE i% < 300000` 167–171 → 147–152 ms, `LOOP UNTIL f >= 300000` 171–184 → 153–156 ms.

## Phase 5 — VM bridge state and interrupts

The VM fidelity work that depends on Phase 4: bridged locals change shape
with locals on a stack (4.6) and heap variable records (4.7), and the VM's
interrupt check relies on interrupt sources signalling (4.3).

- [x] **Bridge state flow.** C2 (local strings) and C3 (by-reference parameters through `local_ref_val`) were fixed with Phase 3 and are covered by `t318` and `t328`. C4 does not arise: REDIM and ERASE find only globals, in upstream's interpreter as in ours ("Cannot find a"), and a bridged statement that writes a local array's elements writes the VM's own data, which the bridge hands over as a pointer variable.
  - A string array element passed to a SUB or FUNCTION was not passed by reference in the VM: the callee's cell was read from inside the packed string data, so its writes were lost and element 0 was overwritten with a pointer (a crash in the baseline build). `OP_PUSHREF_AELEM` now marks a string element (flag 2) and the parameter is bound to the element's bytes, with the element's LENGTH (`BC_STK_SREF_SELEM`). Test `t344` (own writes, bridged writes, a reference passed on, a FUNCTION, LENGTH).
- [x] **Interrupts under FRUN (C1).** The interpreter's dispatchers are split into finding a due interrupt (`IntDue()`: the Pico's in `MM_Misc.c`, `mmbasic_runtime_interrupt_due()` for host, ESP32 and pc386) and entering it, so the VM enters it its own way:
  - The VM takes an interrupt between statements: at every backward jump (loops, a GOTO back, a GOTO to a line worked out at run time) when `IntReady` is set, as well as every 1024 jumps when it checks for a break, and in PAUSE.
  - A SUB handler is pushed as a compiled call whose frame is marked (`BCCallFrame.is_interrupt`); its return ends the interrupt. A label or numbered line handler is jumped to and ends with the compiled IRETURN (`OP_IRETURN`); IRETURN in the handler SUB ends it there. A SUB the interpreter owns runs through the bridge. IRETURN in a FUNCTION does not compile, so such a program runs interpreted; IRETURN outside an interrupt is "Not in interrupt".
  - The interrupted code's ON ERROR state, MM.ERRNO, MM.ERRMSG$, line and resume point are saved and given back, as the interpreter's IRETURN does, and `InterruptReturn` is set while it runs, so nothing nests.
  - PAUSE follows the interpreter's: fractions of a millisecond count (the VM rounded to whole milliseconds), under 1.5 ms is a busy wait, an interrupted PAUSE waits out its time from when it started, and a PAUSE in an interrupt is not broken into.
  - A `'!FAST` / `'!ASM` block holds its variables in registers, so an interrupt waits for it to end; `checkint` polls only for a break (`docs/asm-syntax.md`).
  - `OPTION COMPILE` no longer falls back when a program arms an interrupt; the compiler's detection of interrupt use is gone. `c02`–`c05` now expect `VM`, and `t259`–`t261`, `t333` run in every leg.
  - The host and ESP32 dispatcher now leaves interrupts alone at the prompt, as the Pico's does (under FRUN it set `InterruptReturn` to a stale `nextstmt`, which blocked every later interrupt).
  - pc386 uses the shared dispatcher with an adapter (watchdog and SETTICK clock in its service hook). Its own dispatcher sent a SUB handler to the SUB statement, which skipped the body and left `InterruptReturn` set; it also kept no error state.
  - Test `t345` (label and numbered line handlers, FOR, DO and GOTO loops, a FUNCTION's loop mid-expression, PAUSE timing, PAUSE in a handler, IRETURN in a SUB, "Not in interrupt").
  - Cost: one load of `IntReady` per backward jump. Host built `-O2`, two interleaved runs of `run_benchmarks.sh`: no VM kernel slower beyond noise (empty FOR loop +0–1%, knivd −0.3%, sieve −3%, julia −14% from code layout); a bare `For i% = 1 To 20000000 : Next` 62 → 69 ms (+11%, 0.35 ns per pass), a DO loop unchanged. The `-O0` host build, which inlines nothing, shows the same loop 13% slower. Taking the interrupt at the next jump rather than every Nth keeps a slow loop body from delaying it N passes.

Exit: the fidelity tests for C1–C3 pass in compare mode.

## Phase 6 — Bridge on shared storage

Remove sync for globals so falling back costs little (C13). The prerequisite is 4.7.

- [x] **Globals live in the interpreter's records.** Each named scalar global is reached through `vm->gref[slot]`, which points at its variable's value in the interpreter's record (`BCValue` and the record's value are both 8-byte unions), so a bridged statement reads and writes it in place and nothing is copied across a bridge:
  - A variable exists from the program's first use of it, as in the interpreter: a slot stays on its own cell until the VM reads, writes or passes it, and its variable is made with that value at the next bridged statement. A CONST's variable is made at the first one. CHAIN and CONTINUE start on the variables there.
  - The core keeps `g_VarGen`, changed whenever a global's record is made, erased or cleared (DIM, ERASE, REDIM, CLEAR, RESTORE CONTEXT). After a bridged statement the VM looks its slots up again only when it has changed: an erased or cleared variable is new again at its next use, a variable a bridged statement made is taken over. Arrays the VM dimensions are handed to the interpreter before the next bridged statement, and its arrays and structures are taken back only when the generation changes, where every bridged statement used to walk every slot both ways.
  - A by-reference parameter bound to a global moves with it onto or off its record. A string's LENGTH (DIM or STATIC) is the record's on both sides. A CONST's variable is a constant, so a bridged statement that changes it is "Cannot change a constant".
  - Also fixed: a name passed to a SUB before the program used it was passed by value (`Bump w : Print w` printed 0); it is made and passed by reference, as the interpreter does. A bridged CLEAR left the VM's values in place.
  - Test `t348`.
  - Host `-O2`, interleaved A/B: a bridged function in a program with 170 globals 7.7 → 1.6 µs per call; knivd on the VM 253.7 → 98.1 ms. A global access is one more load: `a%=a%+1` in a 20M loop 127 → 132–135 ms (+4–6%), `a%=b%` and float updates within noise; every other kernel within noise.
- [x] **Locals stay in VM slots** for speed, and a bridged statement in a SUB or FUNCTION is given **only the locals its text names**. The compiler notes each bridged statement as it is emitted and, at compact, reads its tokens for the names of the SUB's locals (`bc_bridge_site_scan`; every part of a dotted name, and names inside strings, count), keeping the list per statement in a table sorted by code offset (`cs->bsites`) that the bridge looks itself up in. A statement with EXECUTE or EVAL, which can reach any local by a name worked out when it runs, is given all of them, as is one not in the table (code outside a SUB's own, such as a label interrupt handler run inside a SUB, or past `BC_MAX_BRIDGE_SITES`).
  - Test `t349` (local arrays and array parameters, a local hiding a global, by-reference parameters, EVAL, EXECUTE, a FUNCTION).
  - Host `-O2`: a bridged function in a SUB with 31 locals 1.35 → 0.28 µs per call.
- [x] **One name, one type (C21):** the compiler knows a variable by its name without its suffix, as the interpreter's records are, and follows findvar's rules (`bc_find_slot`, `bc_find_local`):
  - A suffix must be the variable's type, and a bare name finds a variable of the default type or one declared with a type (`AS`, `DIM INTEGER`, `CONST`); otherwise "Different type already declared".
  - A name is a scalar or an array, not both ("Array dimensions"). A DIM of a declared name is "already declared" until an ERASE, and a LOCAL that repeats a parameter or LOCAL is "Local variable already declared". A variable cannot take a SUB's or FUNCTION's name, and a FUNCTION is called with its definition's suffix ("Inconsistent type suffix").
  - `OPTION DEFAULT` gives a bare name its type: in the main program from its OPTION DEFAULT on, and in SUBs and FUNCTIONs (parameters, return values, the variables they make) the program's. One that sets a second type, or is inside a SUB, does not compile; under `NONE` a variable without a type does not compile ("Variable type not specified").
  - A declaration pass declares the main program's DIMs before the compile, so a SUB earlier in the source, which runs after them, compiles its uses with the declared type (`Dim x As Integer` after a SUB that prints x printed 2.6 for 3).
  - A compile error under FRUN of the program in memory is reported as the interpreter reports one, on its line; FRUN of a file says `Line N: message` (the old prefix cut messages short at MM.ErrMsg$'s 63 characters).
  - Tests `t346`, `t347`; `c21_one_name_one_type` and `c21_var_named_like_sub` are fixed.
- [x] **Point the bridge at `ProgMemory`** (or the RUN image) instead of keeping a second tokenised copy (C13). RUN under OPTION COMPILE and FRUN of the program in memory already bridge into `ProgMemory` and `subfun[]` as RUN prepared them (`BC_RUN_PROGRAM`), with no copy. Only FRUN of a file, and the host and ansi runners that run a source file, tokenise the program into a buffer of their own (`bc_bridge_prepare_subfun`): the program is in no other place, and FRUN must not replace the program in memory.
- [x] Re-measure the benchmarks; bridging cost per statement recorded.
  - A bridged command no longer lists its text on every call for an error message that seldom comes; the error lists it (`bc_bridge_last_stmt()`). Bridged commands are 0.26 → 0.16 µs (`Option Base 0`) and 0.34 → 0.24 µs (`Poke Var`). An error in a bridged function showed the last bridged command's text; it shows none.
  - Host `-O2`, µs per statement with the loop's own cost taken off:

    | Statement | Interpreted | VM, bridged |
    |---|---|---|
    | `Option Base 0` | 0.21 | 0.16 |
    | `Option Angle Radians` | 0.23 | 0.19 |
    | `Poke Var x%, 0, 1` | 0.28 | 0.23 |
    | `r$ = Bin2Str$(INT8, 1)` | 0.31 | 0.22 |
    | In a SUB with 31 locals: `Option Base 0` | 0.21 | 0.21 |
    | In a SUB with 31 locals: `Poke Var n3, 0, 1` | 0.29 | 0.31 |
    | In a SUB with 31 locals: `r$ = Bin2Str$(INT8, n3)` | 0.33 | 0.31 |

  - Tests: `exec_bridged_cmd_error`, `exec_bridged_fun_error` (`run_immediate_tests.sh`).

Exit: a statement that falls back costs about as much as interpreting it, plus the referenced-locals sync.

## Phase 7 — Per-statement fallback

- [x] **Compiler checkpoint and rollback** per statement: `code_len`, fixups, constants, slots, nesting, labels, line map, error flag. On a bridgeable error, roll back and emit a bridge record for the statement instead.
  - `source_compile_stmt` takes a `SourceCheckpoint` of the counts of every table a statement appends to (code, constants and their pool, slots and hidden slots, SUBs, fixups, line map, labels, locals, local metadata, DATA, pending bridge sites, nesting depth, the statement link) and of the expression parser's statics, compiles the statement, and on a bridgeable error puts them back and bridges the statement. A slot the statement only used keeps its `sub_use` and `scalar_use`: the bridged statement uses the name the same way.
  - The statement is tokenised with the interpreter's error() caught (`source_tokenise_quietly`); when the tokeniser refuses it too, the compile error stands.
- [x] **Classify the 276 error sites:**
  - **Bridgeable:** unsupported command or function forms, and static type errors. The interpreter only raises those when the line runs, so a line that never runs mustn't fail the compile.
  - **Hard errors:** nesting and control structure (NEXT without FOR), `'!ASM`/`'!FAST` pragmas.
  - **Whole-program fallback:** capacity limits (code, slots, SUBs) under `OPTION COMPILE`; a hard error under `FRUN`.
  - By statement: control flow (IF, FOR, DO, SELECT, SUB, FUNCTION, GOTO, GOSUB, RETURN, EXIT, ON, …), declarations (DIM, LOCAL, STATIC, CONST, TYPE, ERASE), the statements whose state the VM keeps (DATA, READ, RESTORE, RUN, CHAIN, STOP, CONTINUE), OPTION, and anything in a TYPE or `'!ASM` block are always compiled (`source_stmt_may_bridge`), as is a statement holding more than one (ELSEIF … THEN a : b). Their errors are hard.
  - The compiler's limits (`Bytecode overflow`, `Too many …`, table and pool sizes, `Nesting too deep`, internal errors, `'!ASM`/`'!FAST` resources) are set with `bc_set_limit_error` and are hard wherever they arise.
  - Every other error is bridgeable. A `'!FAST` loop holding a bridged statement is refused: `'!FAST: line N is run by the interpreter`.
  - Under OPTION COMPILE, t242, t254 and t292 run on the VM (342 of 346, from 339); the four left are DIM, GOTO and STATIC errors and a SUB name the interpreter refuses at load. Of the benchmark corpus only `solar_eclipse` does not compile: its 1994 lines exceed the line map (C14).
  - Tests `t350`, `t351`; `PRINT +` compiles to a bridge and fails when run (`run_immediate_tests.sh`).
- [x] **Expression-level bridge:** an uncompilable expression inside a compiled statement (an IF/WHILE condition, an argument) is evaluated by the interpreter's `evaluate()`, typed by context. The statement itself stays compiled.
  - `source_parse_expression_bridged` checkpoints, compiles the expression, and on a bridgeable error, or a string where the statement needs a number, rolls back and emits a `BRIDGE_FUN` whose function index is `BC_BRIDGE_EVAL`: the bridge runs `evaluate()` on its tokens with the type the statement needs, so "Expected a number" and "Expression syntax" come when the expression is evaluated, as under RUN. Same opcodes, local sync and error path as a bridged function.
  - Used by IF and ELSEIF conditions, DO and LOOP WHILE/UNTIL, FOR's start, limit and step (typed by the loop variable), SELECT CASE (a string when the text has a string constant, a `$` name or a FUNCTION returning a string), and ON's index. Typically a FUNCTION with a structure parameter, which the VM cannot call.
  - Tests `t352`, `t353`.
- [x] **Control flow stays native.** GOTO, GOSUB, RETURN, EXIT, IRETURN and block statements are always compiled (C10). If one can't be compiled, that's a hard error or a whole-program fallback, never a statement bridge.
  - The three whole-statement bridges kept from before (a statement naming a SUB or FUNCTION with a structure parameter, one with CTRLVAL, one with a file number in a variable) bridged a control statement whole: `If Not Eof(#f) Then GoTo there` fell through, and `Do While Area(p) < 30` lost its DO ("LOOP without matching DO"). A control statement (`source_stmt_is_control`) is compiled, its condition bridged as an expression and the statements in a single-line IF bridged one by one.
- [x] **Coverage counters:** compiled vs bridged statements, executed counts, and the first bridge reason per line, for `MM.INFO(COMPILE)` and a `--vm-report` host flag.
  - The compiler counts the statements it compiles and those holding a bridge of their own (`stmt_count`, `stmt_bridged`; a single-line IF counts the statements in it, not itself), and keeps the first bridged statement's line and reason: the compile error it fell back on, the interpreter function or command it calls, or "expression". Asking `MM.INFO(COMPILE)` is not counted.
  - `MM.INFO(COMPILE)` is `VM` when every statement is compiled, else `VM: 66% compiled, line 6: Bin2str$`.
  - `mmbasic_test file.bas --vm-report` runs the VM, then lists the totals and each bridged statement's line and reason with how often a bridge ran on it (`bc_debug_hooks->report_bridge`, `->report_run`; `bc_debug_hooks` is NULL on every other build).
  - Test `c11_coverage`. `c02` and `c09` test for the `VM` prefix; `c06` falls back on a limit (more LOCALs in a SUB than the compiler holds), now that an unknown form is bridged.
- Also fixed:
  - FRUN in a program the VM runs started a nested run on the C stack each time: a program that FRUNs itself crashed the host. It is a request, as RUN and CHAIN are: the VM leaves its program and what started it runs FRUN's (`BC_REQUEST_FRUN`, `bc_frun_file`). FRUN in an interpreted program ends it, as RUN does; it went on with the next statement. Test `t354`.
  - ON with no target, or none after a comma, compiled (`On 1 GoSub` did nothing); it is "Syntax", as in the interpreter. Test `t355`.

Exit: every program in `ports/host_native/tests/` and the benchmark corpus compiles. Unsupported forms appear as bridges in the coverage report, not as compile errors.

Status: every test program compiles but those whose error is the test's point (a DIM, GOTO, STATIC or SUB name the interpreter also refuses, ON without a target) and `c06`, which exceeds a compiler limit on purpose. Of the benchmark corpus, `solar_eclipse` does not: its 1994 lines exceed the line map (C14, Phase 9).

## Phase 8 — SHADOW on device

- [x] `OPTION COMPILE SHADOW`: wherever the VM computes a value (assignment right-hand side, IF/ELSEIF/DO/LOOP condition, drawing arguments), re-evaluate it with the interpreter and stop at the first bit that differs: `SHADOW: compiled 3.5, text 3.25`.
  - `Option.Compile` is `OPTION_COMPILE_OFF`, `_ON` or `_SHADOW` (0, 1, 2; `FileIO.h`). SHADOW compiles like ON, for RUN and FRUN, with `cs->shadow` set; `OPTION LIST` shows it and `MM.INFO(COMPILE)` reads `SHADOW` until a program runs.
  - The checked values: an assignment's right-hand side (a scalar, an array element, a structure member), converted to the target's type first; IF, ELSEIF, DO, LOOP and WHILE conditions, by truth; FOR's start, limit and step, as the loop variable's type; INC's amount; each argument of BOX, RBOX, ARC, TRIANGLE, CIRCLE, LINE, PIXEL and TEXT.
  - `OP_SHADOW kind:16 len:16 tokens`, emitted after the value with the text it was compiled from, tokenised as the expression bridge's is (`source_emit_expr_text`). It is a bridge site, so in a SUB it gets the locals its text names, without counting as a bridge for coverage. `bc_bridge_shadow` evaluates the text through `bc_bridge_call_fun(BC_BRIDGE_EVAL)` and compares bits (strings byte by byte, conditions by truth): `SHADOW: compiled 4, text 3`, `SHADOW: compiled "abc!", text "abc"`, `SHADOW: condition compiled 0, text 1`. It is an ordinary error, on the statement's line.
  - Not checked: a literal; a value in an explicit `'!FAST` loop, which becomes register code (a loop the compiler would convert on its own stays bytecode under SHADOW).
- [x] Skip checking where the interpreter would repeat a side effect: statements calling a user FUNCTION, `RND`, `TIMER`, `INKEY$`, `KEYDOWN(`, `MATH(RAND)` or `MM.INFO(`, as upstream does.
  - `cs->shadow_impure` counts the calls compiled whose second evaluation would differ or act again: a FUNCTION, RND, TIMER, INKEY$, KEYDOWN, PIN, DATE$, TIME$, and any MM.INFO. A value holding one, or any bridge (MATH(RAND) is one), is not checked.
- [x] Depends on Phase 6 (the interpreter must see the same globals) and Phase 7 (the expression bridge is the re-evaluation path).
- Host: `mmbasic_test f.bas --run-shadow` runs RUN under SHADOW; `--shadow-skew` changes each checked value first, to see a difference reported. The default compare run adds a fourth leg, SHADOW, whose output and status must equal the compiled RUN's, so every test in `tests/` is also checked under SHADOW. Tests `c12_shadow`, `c13_shadow_reports`; `c08` accepts SHADOW.
- Found by SHADOW and fixed:
  - A statement bridged in a SUB saw an unsuffixed `AS INTEGER` or `AS STRING` local or parameter as the default type (float): the sync made it without `T_IMPLIED`, so findvar ignored the type asked for, and the interpreter read the integer's bits as a float near 0. `total = a + b + Area(q)` gave 4617315517961601024. Test `t356`.
- Also fixed:
  - The jump peephole fused a compare with the jump after it by the last byte emitted alone. A condition the interpreter evaluates ends in its text, and `If Area(a) > LIMIT Then` ends in `T`, `OP_LE_F`'s value: the byte was deleted ("Expression syntax"). A compare fuses only when it is the last op emitted (`cs->cmp_end`). Test `t352`.

Exit: every test program runs under SHADOW with no difference reported (390 in compare mode, the rest by `--run-shadow`); the benchmark corpus runs as under ON. `solar_eclipse` does not compile under either (its checks overflow the code under SHADOW).

## Phase 9 — Performance follow-ups

Only after fidelity is done and measured:

- [x] Re-run the device benchmark comparison against upstream Route B on an RP2350: [Device results](#device-results-2026-12-11-rp2350b-336-mhz).
  - The run found `'!ASM` labels undefined in a program run from memory: RUN under OPTION COMPILE ON and FRUN with no file name compile a listing of the tokenised program, where `.name:` has become `.name`. A `.name` alone on its line, or followed only by a comment, now defines the label. Tests `c14`, `c15`.
  - A program with an `'!ASM` block that RUN would interpret (OPTION COMPILE OFF, a library loaded, or the compiler refusing it) failed at its first assembly line with "Invalid character: .". RUN now stops before the program starts, with `'!ASM needs OPTION COMPILE ON or FRUN` or `'!ASM not compiled: <reason>` on the line the compiler stopped at. Tests `c16`, `c17`.
  - `MULSHR(a, b, bits)` was the VM's alone: the interpreter stopped at it ("MULSHR is not declared"), so a program using it failed whenever RUN interpreted it. The interpreter has it now. The function table is full (a 128th function token would be 0xFF, the end-of-program mark), so it has no token: in `getvalue`, a name `MULSHR` followed by a bracket, with no FUNCTION or array of that name, is the built-in. Both engines compute it in `core/mmbasic/mm_mulshr.h`, moved there from `bc_vm.c` unchanged. Tests `t358`–`t360`; `t137`, `t176` and `t178` now run in both engines.
    - Interpreted, `MulShr(x, y, 20)` costs about 0.69 µs against 0.42 µs for `(x * y) \ 2^20` (host): a function call costs more than two operators. Unlike that form, it does not overflow.
    - The compiler took `MULSHR(` for the built-in even when the program defined a FUNCTION or an array of that name, which the interpreter calls or indexes: `a% = MulShr(3, 4, 1)` with `Function MulShr` gave 6 compiled and 341 interpreted. It now does as the interpreter does. Tests `t361`, `t362`.
    - SHADOW checks values holding `MULSHR`, which it skipped while the interpreter could not evaluate it. Test `c18`.
  - Nothing checked that RUN under OPTION COMPILE ON turns `'!FAST` loops and `'!ASM` blocks into fast loops. `run_optimizer_tests.sh` now compares the fast loops in compiled RUN's disassembly with FRUN's for `t178`–`t181` and `t183`; with the `'!ASM` label fix reversed, `t183` fails.
  - An error in a program started by RUN from a compiled program was tagged with the VM line of that RUN (``Error (FRUN line 4 in `Run`)``). A run request now clears the bridged statement's line. Test `c17`.
- [ ] The same on an RP2040.
- [x] Raise the RP2040 compile-table limits if `OPTION COMPILE` programs hit them, within the heap gained in 4.7.
  - Measured by compiling every test and every program under `demos/` with the RP2040 tables (a host build with `ports/bc_tables_rp2040.h` forced in) and comparing `MM.INFO(COMPILE)` with the normal host build. Only the SUB/FUNCTION table was hit: `t339` (65 SUBs) stopped at the 33rd, and `solar_eclipse` has 33.
  - `BC_MAX_SUBFUNS` on the RP2040 goes from 32 to 64. An entry is 58 bytes there (with its locals base), so the compiler's peak heap grows by 1.9 KB; `bc_compiler_compact` shrinks the table to the SUBs used once the compile is done, so a running program pays nothing. `t339` now stops at its 65th SUB.
  - Nothing else in the suite or the demos reaches an RP2040 limit. The CYD keeps its own smaller tables.
- [ ] ~~**Line map (C14):** store it compactly so `solar_eclipse.bas` compiles on RP2350.~~ Dropped: `solar_eclipse` is not a target program.
- [x] **LOCAL arrays:** a SUB that creates three LOCAL arrays is slower in the VM than in the interpreter (baseline: 3.29 µs against 2.40 µs per call).
  - Resolved by the earlier phases: 2.19 µs interpreted, 0.27 µs compiled (8.0×, `bench_micro`, host).
- [x] Check the pc386 floppy size after each phase: 8,704 bytes free after Phases 8 and 9 (12,800 before Phase 8).
- Revisit save-time symbols only if RUN-mode interpretation still matters once `OPTION COMPILE ON` is common.
- Also fixed:
  - The VM compiled a DIM'd global with the name of a SUB or FUNCTION defined later in the program; the interpreter refuses it ("A sub/fun has the same name"). After the declaration pass, `bc_check_global_names` compares every global with the SUB/FUNCTION names, and the error is reported on the DIM's line. Test `t357`. The `sieveasm` benchmark had this clash (`count%` and `FUNCTION count`) and stopped under both engines; its variable is now `nprimes%`.

## Order

Phases are numbered in the order they run.

```
P0 ── P1 ── P2 ── P3 ── P4.1 … P4.8 ── P5 ── P6 ── P7 ── P8 ── P9
```

`OPTION COMPILE` (Phase 1) shipped first, behind whole-program fallback, so
each later phase shows up as more programs reported `VM` by
`MM.INFO(COMPILE)`. Phase 3 depends only on Phase 2 and could run alongside
Phase 4; Phase 5 needs 4.3, 4.6 and 4.7.

## Decisions

Decided 2026-12-07:

- **`ON ERROR SKIP` in the VM matches the interpreter exactly.** There are no
  backward-compatibility concerns for existing FRUN programs.
- **`OPTION COMPILE` is coded early** (Phase 1, right after Phase 0), with
  whole-program fallback until Phase 7.
- **Default `OFF`.**

- **Variable records move into the heap (4.7), accepting the compatibility
  break** that upstream made: CSUB CallTable 0x60 (`PicoCFunctions.h:74`),
  `PEEK/POKE VARTBL` (`MM_Misc.c:2527, 2697`) and the SAVE CONTEXT format
  (`FileIO.c:1537`) follow upstream's new behaviour.
- **The interpreter targets functional parity with upstream:** every language
  feature and command behaves as upstream's does. Performance internals are
  adopted where they pay for us.
- **Save-time symbols are not adopted.** Functional parity comes from
  accepting `OPTION SYMBOLS OFF` with upstream's placement rules and errors as
  a no-op (true-up plan T4). The storage format is revisited only if
  interpreted-`RUN` speed becomes a priority. Background: true-up survey §3.6.
