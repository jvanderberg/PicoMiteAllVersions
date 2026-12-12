# Upstream survey: UKTailwind/PicoMite V8.00.00RC1 vs this fork

Surveyed 2026-12-06/07 against our `main` at `603391f`. Upstream reference:
`UKTailwind/PicoMite` at `105ffce` (2026-12-06, V8.00.00RC1, `MM.VER 8.000051`).

The companion plan is [`../upstream-trueup-plan.md`](../upstream-trueup-plan.md).

## 1. Where upstream is now

### The repository moved

`UKTailwind/PicoMiteAllVersions` (our `upstream` remote) is frozen. Its last
commit, `880b1a3` (2026-06-30), marks it superseded at MMBasic 6.03.00RC25.
Development continues in **`UKTailwind/PicoMite`** (`https://github.com/UKTailwind/PicoMite`):

- Real git history: 1502 commits from 2026-06-27 to 2026-12-06, with
  descriptive subjects and issue numbers (`Issue #96: …`). Peak cadence was
  Sep–Oct 2026 (613 and 492 commits). The "Add files via upload" zip drops are
  gone, so `git log -S`, `git log --grep` and per-commit diffs work.
- Tags per release: `PicoMite-V7.00.00RC0` … `PicoMite-V7.00.00` (2026-11-22),
  `PicoMite-V8.00.00b1` … `b7`, `PicoMite-V8.00.00RC1`.
- No LICENSE file; the MMBasic licence lives in the source headers as before.
  `loader/pmimg.h` (app ABI) is MIT.
- Built against an **unmodified** Pico SDK 2.3.1 (they also moved the GPIO IRQ
  dispatcher into RAM at link time — the same direction as our
  `picomite_gpio_irq.c`), arm-gcc 13.3.1, and a patched TinyUSB master
  (`e20482387`) kept in a sibling directory.

### Version timeline since our last catch-up baseline

Our earlier catch-up (`docs/upstream-catchup-plan.md`) was baselined on
`PicoMiteAllVersions@04f81d0`, 6.02.02B0 (2026-04-05).

| Release | Date | Headline |
|---|---|---|
| 6.03.00 | ~2026-06 | FM file manager, long-line editor, Beautify, DO UNTIL, GUI LISTBOX/SLIDER/CURSOR, HTTPS/TLS on WebMite, USB CDC host, OV2640/OV7670, PicoMiteMIN, "just-in-time" bytecode (trace cache) |
| 6.03.01 | ~2026-07 | SDK 2.3.0, OV5640, WEB PING, HID-descriptor mouse decoding |
| 6.04.00 | 2026-09/10 | Single-element dims, whole-array assignment, array-returning functions, LIBRARY LOAD, PSRAM image slots, FRAMEBUFFER MERGE layer 2, mmb2csub (BASIC→CSUB compiler), TinyUSB 0.21, PLAY BBC SOUND/ENVELOPE, HELP file, boot robustness; trace cache removed |
| 7.00.00 | 2026-11-22 | "Route B" compiler (`OPTION COMPILE`, RP2350), symbol tables / label index, variables in heap, ZMODEM, Print Screen, SAVE PNG, Bluetooth host/speakers, PicoMitePC3, `-2^2 = -4`, listings to file/printer |
| 8.00.00RC1 | 2026-12-06 | Loadable `.app` programs (Doom, NES, C64, Spectrum, CP/M, MicroPython, curl, ScummVM…), USER modules, threads, SQL, FRAMEBUFFER WARPH/WARPV/AFFINE/SPAN, PLAY MODSAMPLE extensions, SD in 4-bit SDIO, **official PicoMitePicoCalc firmware**, 444/504 MHz |

Release notes in the upstream tree: `V6.03.00 Release notes`, `V6.03.01 Release
notes` (root); `docs/V6.04.00_release_notes.md` (627 lines),
`docs/V7.00.00_release_notes.md` (4209), `docs/V7.00.00_Changes_since_V6.03.01.md`
(1760), `docs/V8.00.00_release_notes.md` (886).

### Upstream source layout → ours

Upstream reorganised the flat tree into per-subsystem directories. The mapping
for the files we will port from:

| Upstream | Lines | Ours | Lines |
|---|---|---|---|
| `core/Commands.c` | 10992 | `core/mmbasic/Commands.c` | 4921 |
| `core/MMBasic.c` | 8934 | `core/mmbasic/MMBasic.c` | 4391 |
| `core/Functions.c` | 2023 | `core/mmbasic/Functions.c` | 1615 |
| `core/MATHS.c` | 4680 | `core/mmbasic/MATHS.c` | 3186 |
| `core/Memory.c` | 2740 | `core/mmbasic/Memory.c` | 1178 |
| `core/Operators.c`, `core/MM_Misc.c`, `core/CFunction.c` | — | same names under `core/mmbasic/` | — |
| `core/Symbols.c`, `core/Stream.c` (Route B), `core/Thread.c` | — | none | — |
| `misc/Editor.c` | 9470 | `core/mmbasic/Editor.c` | 1782 |
| `misc/FileIO.c` | 8974 | `core/mmbasic/FileIO.c` | 4159 |
| `misc/External.c`, `misc/XModem.c` | — | `core/mmbasic/External.c`, `core/mmbasic/XModem.c` | — |
| `misc/ZModem.c`, `misc/Loader.c`, `misc/LoaderNet.c`, `misc/User.c`, `misc/SQL.c`, `misc/SDIO.c` | — | none | — |
| `graphics/Draw.c` | 6745 | `core/mmbasic/Draw.c` | 6393 |
| `graphics/RGB121.c` | — | `shared/gfx/RGB121.c` | — |
| `graphics/GUI.c` | — | `drivers/gui_controls/GUI.c` | — |
| `graphics/Draw3D.c` | — | `drivers/gfx_3d/` | — |
| `graphics/Warp.c` (816), `PngEncoder.c` (292), `Turtle.c` (~1.1k), `Raycaster.c` (~1.7k), `TileMap.c`, `Sprite.c`, `Blit.c`, `FrameBuffer.c` | — | TILEMAP/SPRITE/BLIT live in our `Draw.c`; the rest are absent | — |
| `io/Audio.c` | 3985 | `shared/audio/Audio.c` (+ `drivers/audio_*`) | 626 |
| `io/AudioBBC.c` | 583 | none | — |
| `io/I2C.c` (PicoCalc keyboard inside) | — | `drivers/i2c_bus/I2C.c`, `drivers/i2c_picocalc_kbd/` | — |
| `io/GPS.c`, `Onewire.c`, `SPI.c`, `Serial.c` | — | `drivers/gps/`, `drivers/onewire/`, `drivers/spi_bus/`, `drivers/serial/` | — |
| `input/Keyboard.c`, `USBKeyboard.c`, `mouse.c` | — | `drivers/ps2_matrix/`, `drivers/usb_host_kbd/`, `drivers/ps2_mouse/` | — |
| `third_party_mod/{hxcmod,picojpeg,upng,re,…}.c` | — | `third_party/<lib>/` | — |
| `AllCommands.h` | 929 (367 tokens) | `core/mmbasic/AllCommands.h` + `ports/*/port_tokens.h` | 767 (311 core tokens) |

Upstream's interpreter core is 2–5× larger than ours in the files that matter.
Very little transplants verbatim; ports are by feature, citing upstream
commits.

### Token table difference

Tokens upstream registers that no file in our tree registers (core
`AllCommands.h` plus every `ports/*/port_tokens.h`), filtered for false
positives:

`ASTRO`, `BASE$(`, `BEZIER`, `BITSTREAM`, `BLUETOOTH`, `CALC`, `CLICK(`,
`DEVICE(`, `FILL`, `FM`, `FRAME(`, `I2CLCD`, `IRQ NEXT`, `IRQ PREV`, `KEYBOARD`,
`LINPUT(`, `LMID(`, `LOCATION`, `MANDELBROT`, `ONESHOT`, `RAY`, `RESOLUTION`,
`SCHANGE$(`, `SLEW`, `SPI(`, `SPI2(`, `SQL`, `SQL(`, `STAR`, `STEPPER`, `THREAD`,
`TMC22XX`, `TOPBOTTOM(`, `TURTLE`, `USER`, `USER(`, `YMODEM`, `ZMODEM`.

Tokens only we have: `EOF(`, `LOC(`, `LOF(` (upstream merged these into
`EOFLOCLOF(`), `FASTGFX`, `FRUN`, `OCT$(`, `QUIT`, `SB16`, `SYS`.

Many upstream additions are sub-commands of existing tokens and do not show in
this diff: `FRAMEBUFFER WARPH/WARPV/AFFINE/SPAN/MERGE`, `PLAY BBC …`,
`PLAY MODSAMPLE …`, `TILEMAP LOAD`, `MATH CLAMP`, `LIBRARY LOAD`, `SAVE PNG`,
`GUI LISTBOX/SLIDER/CURSOR`, `WEB PING`, `OPTION TIMEZONE`, `OPTION COMPILE`,
`OPTION SYMBOLS`, `OPTION PROFILING`, `MM.ERRLINE`, `MM.INFO(…)` additions.

## 2. Bugs present in our tree

Each entry was reproduced on `ports/host_native/build/mmbasic_test` at
`603391f` (marked **run**) or confirmed by reading our code against the
upstream fix (marked **code**). "I" = interpreter (`--interp`), "V" = VM
(`--vm`). Upstream fix references are commits in `UKTailwind/PicoMite`
or release-note items where no single commit was isolated.

### 2.1 Memory safety

| # | Bug | Repro | Engines | Ours | Upstream fix |
|---|---|---|---|---|---|
| M1 | `STR2BIN` with >8 bytes overruns the stack | `x = Str2Bin(INT64, String$(200,"A"))` → **segfault** (rc 139) | I+V | `Functions.c:fun_str2bin` | `748fdc4` (#70) |
| M2 | MIN(/MAX( rewrite grows a tokenised line past 255 bytes | 21× `x = Min(1,2):` on one line → **abort** (rc 134) in I; V rejects the same valid line with "Expected ',' in MIN/MAX" | I (crash), V (wrong reject) | `MMBasic.c:tokenise` | V7 RC1 item #8 |
| M3 | `DIM s$ LENGTH n = "longer"` writes past the variable | `Dim s$ Length 3 = "abcdefghij"` → `s$` empty, no error | I+V | `Commands.c` `SetValue`/`cmd_dim` (unchecked `Mstrcpy`) | `9749c83` (#11) |
| M4 | `FORMAT$` sprintfs into 256 bytes before checking length | `Format$(1.5, String$(250,"a")+"%20.3f")`, `Format$(1,"%300f")` | I+V (**code**); in V, the error under `ON ERROR SKIP` also corrupts VM state — see V2 | `shared/mmbasic/mm_misc_shared.c:fun_format` | `02120e4` (#71) |
| M5 | `LONGSTRING LOAD` copies the uncut count; `LEFT/RIGHT/MID` accept negative counts; `COPY` counts the length word as data (8 bytes over) | — | **code** | `mm_misc_shared.c:cmd_longString` | `8d44510` (#72) |
| M6 | `LGETSTR$` of 255 chars writes a zero byte past the string | — | **code** (`*p = 0`) | `mm_misc_shared.c:fun_LGetStr` | `3654b6e` (#162) |
| M7 | `LINSTR` regex form with start < 1 reads before the array | — | **code** | `mm_misc_shared.c:fun_LInstr` | `7b807c7` (#77) |
| M8 | `MATH AES128`/`BASE64` ignore the destination's `LENGTH` | — | **code** (`card >= 256` only) | `MATHS.c` | `51a1a57` (#73) |
| M9 | BLIT nibble buffer `tobuff[w/2]` is one byte short for odd widths | — | **code**, 5 sites | `Draw.c` | `4f51062` (#63) |
| M10 | `LOAD JPG` greyscale writes 3 bytes/pixel into a `comps`-sized row | — | **code** | `FileIO.c:LoadJPGImage` | `8ade6c8` |
| M11 | `SPRITE LOAD`: unbounded width memsets past `buff[256]`, reads one sprite too many, reuses a buffer of a different size, huge heights | — | **code** | `Draw.c:loadsprite` | `830e0cf`, `0c918d8` (#64, #91), V8 notes |
| M12 | Directory + name copied into 63-char path buffers without length checks | — | **code** (host uses a different FS path) | `FileIO.c` `getfullfilename`, `cmd_kill`, `fullpath`, `chdir` | `0518dfc` |
| M13 | `MATH CHI` indexes `chitable[51]` with df = cols×rows | — | **code** | `MATHS.c` | 6.04 notes |
| M14 | MOD pattern number ≥128 or song length >128 runs past tables | — | **code** | `third_party/hxcmod/hxcmod.c` | `1da5d48` |
| M15 | A heap block at the very start of the heap/PSRAM is never freed (`>` should be `>=`) — leak, and a slowdown in string-heavy programs | — | **code** | `MMBasic.c` `ClearVars` (~3596/3616/3625), `Memory.c:FreeMemory` (~885) | `b61ed31` |
| M16 | `EXECUTE "runs = 5"` is parsed as `RUN` | → program restarts; host **segfaults** (rc 139) | I+V | `Commands.c:execute` | `94d4da1` (#108) |
| M17 | `pinlist[]`/`i2clist[]` are stored pre-tokenised with token numbers from before `End Type` and `Frun` were inserted; `For` now decodes as `Exit`, `Print` as `Next`, etc. `LIST PINS` and `LIST SYSTEM I2C` run garbage | — | **code** (decoded by hand) | `Commands.c:72-79` | upstream hit the same thing and rewrote the I2C listing in C: `be4905b` |

### 2.2 Wrong results (no error raised)

| # | Bug | Repro → our output | Engines | Ours | Upstream fix |
|---|---|---|---|---|---|
| W1 | One-letter SUB alone on a line skips the next line | `Sub a … End Sub` / `a` / `Print "next line"` → next line not printed | I | `MMBasic.c:ExecuteProgram` | `7aeafe8` |
| W2 | `DO … LOOP` inside a recursive SUB | → "LOOP without a matching DO" | I | `Commands.c:cmd_do/cmd_loop` | `74f8f23` (#33) |
| W3 | Bare `NEXT` inside a recursive SUB | → "Cannot find a matching FOR" | I | `Commands.c:cmd_next` | V7 beta 4/5 |
| W4 | `ON ERROR SKIP n` count consumed by the statements of a FUNCTION the line calls | `On Error Skip 1` / `y = F(1) + zz(1)` → I: error not skipped; V: skipped but `MM.ERRNO` = 0 | I+V (differently) | `ExecuteProgram` | `74f8f23` (#34) |
| W5 | Assignment splits on the first `=` | `a(Choice(k = 1, 1, 2)) = 5` → I: Syntax; V: compile error | I+V | `Commands.c:cmd_let`; `bc_source.c` | `ad5caaf` (#101) |
| W6 | Struct member as an array index returns raw float bits | `f(pp.x)` → `4609434218613702656` | I | `MMBasic.c` findvar/evaluate | V7 RC1 item #7 |
| W7 | `SUB MM.END` not run when the program runs off its last line | → "mmend ran" never printed | I+V | end-of-program path (`Commands.c` ~1487) | `8a9e3b6` (#66) |
| W8 | `CHOICE` treats 0.5 as false | `Choice(0.5,"T","F")` → `F` | I+V | `Functions.c:fun_ternary` | #61 |
| W9 | `ERROR "50% off"` passes the message as a format string | → `501803149792 off` | I | `cmd_error` | `3bc65b5` (#110) |
| W10 | `MySub (a-b)\8-1` passes only `(a-b)` | → `x= 8` (should be 0); V rejects with "Unsupported source syntax" | I (wrong), V (reject) | `MMBasic.c:DefinedSubFun`; `bc_source.c` | V7 RC5 |
| W11 | `REDIM` truncates its argument text at 32 chars | `ReDim Preserve sensor_readings(reading_count% + 1)` → Syntax | I+V | `Commands.c:cmd_redim` | `884269c` (#21) |
| W12 | `-INF` prints as `0e+2147483647` | `x = -1e308 * 10 : Print x` | I+V | number formatting (`MMBasic.c`/`Functions.c`) | 6.04 notes |
| W13 | `INT`/`FIX` beyond ±2^63 | `Int(1e30)` → I: `9223372036854775807`; V: `1e+30` (engines disagree; upstream raises "Number too large") | I+V | `Functions.c` | 6.04 notes |
| W14 | `ABS`/`SGN` fail above 9.2e18 | `Abs(-1e20)` → I: "Number too large"; V: correct | I | `Functions.c` | 6.04 notes |
| W15 | Array subscript beyond 32 bits wraps | `Dim a(3): a(1)=7: Print a(4294967297)` → I: `7`; V: error (correct) | I | `MMBasic.c` index evaluation | 6.04 notes |
| W16 | Integer `^` with a huge exponent loops | `x%^4000000000` → I: 2.7 s on host (minutes on device, no Ctrl-C); V: 0.01 s | I | `Operators.c` | 6.04 notes |
| W17 | `MATH RANDOMIZE 0` makes `MATH(RAND)` always 0; seeds ≥ 2^31 refused; Mersenne Twister seeded with 6069 instead of 69069 | `Math Randomize 0: Print Math(Rand)` → `0 0` | I+V | `MATHS.c:126` | `4861a1a` (#69), V7 RC3 |
| W18 | `-2^2` gives 4 | → `4` (upstream now -4) | I+V | `Operators.c`/evaluator precedence | `ad6d52f` (#96) — a semantic change, see plan |

### 2.3 VM-only and engine-divergence bugs (not in upstream's notes)

| # | Bug | Repro → our output |
|---|---|---|
| V1 | `MM.ERRMSG$` / `MM.ERRNO` are not set in the VM under `ON ERROR SKIP` | `On Error Skip: Error "plain": Print MM.ErrMsg$; MM.ErrNo` → I: `[plain] 16`; V: `[] 0`. Same for `1/0` |
| V2 | A runtime error inside `FORMAT$` under `ON ERROR SKIP` corrupts VM state | `p_fmt` → "PC: 0x45782 (offset 284546 / 75) … Stack underflow" |
| V3 | Whole-array copy runs but copies nothing | `Dim c%(3), d%(3): c%(2)=9: d%() = c%(): Print d%(2)` → I: "Dimensions" error; V: `0` |
| V4 | `DO UNTIL cond … LOOP` | I: Syntax (`Commands.c:cmd_do` ~2276); V: works (`bc_source.c` ~6972) |
| V5 | `T : T : T` (three calls to SUB `T` on one line) | I: runs; V: compile error "Duplicate label 'T'". **Fixed:** the VM read `T :` as a label; it now follows the tokeniser (label only at line start, colon directly after the name) |
| V6 | 21× `Min(` on one line | V: compile error "Expected ',' in MIN/MAX" on valid source (see M2) |
| V7 | VM refuses `MM.INFO(` entirely | `x = MM.Info(HEAP)` → "Unsupported VM function: MM" (found running upstream's `Bas/bench` programs) |
| V8 | VM refuses `STR$` with format arguments | `Str$(x, 0, 3)` → "Expected ')' after STR$" |
| V10 | Integer `^` with a variable exponent is a float in the VM | `e% = 62: Print 2 ^ e%` → I: `4611686018427387904`; V: `4.611686018e+18`. The interpreter's result type follows the exponent's sign at run time; the VM types it at compile time. A non-negative constant exponent compiles to an integer power |
| V11 | The VM's `PRINT #n` counts `TAB()` and `POS` from the console's column | `Print "console";` then `Print #1, "abc"; Tab(10); "d"` → I: `abc      d`; V: `abc  d`. The interpreter gives each file its own column (#38); the VM evaluates `TAB()` with the console's |
| V9 | `MM.INFO(CPUSPEED)` is not a string on host | upstream's own benchmarks do `Val(MM.Info(CPUSPEED))` → "Expected a string" on host. The device `fun_info` already returns a string; host ports link a stub `fun_info` (`host_peripheral_stubs.c`) that returns integer 0 for any key it doesn't know (`CPUSPEED`, `VERSION`, `HEAP`, …) |

### 2.4 Suspected, not yet confirmed

- **ON ERROR IGNORE lost after an interrupt.** Confirmed and fixed:
  `runtime/runtime_interrupt.c` saved 0 whenever the skip value was not
  positive, so a main program's `ON ERROR IGNORE` (-1) was wiped when an
  interrupt returned. It now saves the value as-is, as upstream's #86 does.
- **CIRCLE outline gaps with aspect > 1 and width 1.** Confirmed and fixed:
  upstream's `79168bf` joins the points with short runs and bridges the 45°
  point. The VM had its own copy of the outline loop; both engines now call
  one `DrawCircleOutline` (`t301_circle_aspect_outline`).
- **PNG `width*height*bpp` can overflow 32 bits in our upng path.** Confirmed
  and fixed: upng refuses a width or height of 0 or over 16384 (upstream's
  limit) and sizes its buffers in 64 bits.
- **Shapes drawn off-screen draw a line along the edge** because both ends
  were clamped independently, in every driver's `DrawRectangle`. Confirmed
  and fixed: upstream's `ClipRectangle` (`cd31f0b`) is in `Draw.h` and every
  driver's `DrawRectangle` uses it; the host and web framebuffers skip a
  rectangle that is wholly off-screen (`t305_clip_offscreen`).
- **REPL-state bugs.** Confirmed and fixed: ON ERROR left set at the prompt
  after a run (#35); calling a SUB at the prompt after an error inside a SUB
  (#87: the stopped call's locals are cleared first); CONTINUE after a break
  inside a SUB (#94: CONTINUE restores the SUB's local level, and refuses
  after a SUB has run at the prompt). REPL shim tests.
- **`PRINT` comma columns / `TAB`, and `PRINT #n` using the console's
  column** (#37, #38). Confirmed and fixed in the interpreter: a comma moves
  to the next 8-column stop, and each file keeps its own column
  (`t299_print_columns`). The VM's file column is V11.
- **`DIR$` loop that KILLs files.** Doesn't apply: our `DIR$` keeps its own
  directory handle open across calls, and a loop KILLing 40 files kills all
  40. Upstream's guard against reopening an open littlefs directory handle is
  ported (`lfs_dir_reopen` in `FileIO.c`).
- **`ON KEY` staying armed after the program ends.** Confirmed and fixed:
  END disarms it (REPL shim test, `t300_on_key_select`).
- **32-character names accepted.** Confirmed and fixed in both engines: a
  variable, label, SUB or FUNCTION name is at most 31 characters, and a
  STATIC's SUB name plus variable name at most 31 together
  (`t306_name_lengths`–`t310_static_name_too_long`).

### 2.5 Test-infrastructure gap (closed)

`SETTICK` never fired in `mmbasic_test`, and it never fired on WASM, stdio,
ansi, ESP32-S3 or the CYD either: `cmd_settick` was an empty stub there, the
shared interrupt dispatcher had no tick, ON KEY or MATH PID check, and only
`host_sim_server.c` advanced `TickTimer[]`. The counters now advance from the
shared runtime and the dispatch is shared, so interrupt fixes can be tested
on host (`t259_settick`, `t260_on_error_interrupt`, `t261_math_pid_interval`).

### 2.6 Upstream fixes that do NOT apply to us

- REDIM losing INTEGER/STRING type (`ad13129`): our REDIM keeps type (probed).
- WAV/FLAC with more than 2 channels: `shared/audio/audio_stream.c` already checks.
- EDIT of a missing file: we already start with `p = EdBuff`.
- ON ERROR set inside an interrupt leaking out (#86): our restore is unconditional.
- Bugs introduced upstream after our fork: FOR/DO lines ending `: '` (since
  6.03), MAX/MIN clamping at ±3.4e38, the 255-byte tokenised-line refusal, LMID.
- Not reproduced: FOR after THEN in a single-line IF (#147), STATIC bound to
  the wrong SUB, ELSEIF error line, `RIGHT$` with one argument, `LEFT$ (`,
  `remaining = Max(3,7)`, PAUSE > 36 minutes.

## 3. Features

Portability: **C** portable core (every target), **H** needs a HAL hook /
driver, **D** device-only. Value is for PicoCalc plus host/web users.

### 3.1 Language

| Feature | Upstream | We have? | Port | Value | Effort | Upstream refs |
|---|---|---|---|---|---|---|
| `DO UNTIL … LOOP` | 6.03 | VM only (V4) | C | H | S | `2f9581f`, manual `a2c5acb` |
| Single-element dimensions (`DIM a(0)` under BASE 0) | 6.04 | No ("Dimensions") | C | M | S | `d2a22dc`, `b02e3b2` |
| Whole-array assignment `b%() = a%()` | 6.04 | No (V3) | C | H | S–M | `45579d1` |
| Functions returning arrays `FUNCTION f() AS INTEGER(n)` | 6.04 | No | C | M | M | `9ca920a` |
| `MM.ERRLINE` | 6.04 | No (silently a new variable) | C | M | S | `7266eb8` |
| `BASE$(base, n [,chars])` | 6.04 | No | C | M | S | 6.04 notes |
| `MATH CLAMP in(), lo, hi, out()` | 6.04 | No | C | M | S | `2310038` |
| `-2^2 = -4` | 7.00 | No | C | M | S | `ad6d52f` |
| `LIBRARY LOAD f$[,…8 files] [,O] [,RAM]`, hashed/idempotent; `READ` falls through to library `DATA`; `FLASH ERASE` from a running program | 6.04 | No (`cmd_library` is SAVE/LIST/DELETE/DISK; stub on host/esp32/pc386) | C (+flash HAL) | M | M | `19b376b`, `5d87981` |
| `LOAD f$ [,C] [,R]` crunch while loading | 6.04 | No | C | M | S | `c9da246` |
| Variables may have a command's name (#149) | 7.00 RC8 | Mostly works | C | L | S | V7 notes |
| `/* */` placement checked at load | 7.00 RC3 | No | C | L | S | V7 notes |
| `OPTION PICOMITE` (no-op for CMM2 programs) | 7.00 RC8 | No | C | L | XS | V7 notes |
| I2C/SPI/ONEWIRE `READ` into a structure member | 7.00 | No | H | L | S | V7 notes |
| `OPTION SYMBOLS OFF` | 7.00 | No | — | n/a: tied to upstream's symbol tables | — | — |

### 3.2 Editor and console

| Feature | Upstream | We have? | Port | Value | Effort | Refs |
|---|---|---|---|---|---|---|
| Long-line editing without splitting | 6.03 | No | C | **H** on PicoCalc (53 cols) | M | 6.03 notes; fixes `c5528a6`, `bea36e9` |
| Beautify (F12 / Ctrl-A) | 6.03 | No | C | M | M | `bea36e9` |
| `LIST` scrolls forwards/backwards | 6.03 | No | C | M | S | 6.03 notes |
| `FM` file manager | 6.03 | No | C (audio/image preview via H) | **H** | L (upstream `Editor.c` 9.5k vs our 1.8k) | `docs/FM_User_Manual.md` |
| Calculator mode at the prompt | 6.03 | No | C | L | S | 6.03 notes |
| `HELP` reading generated `help.txt` / `helpmin.txt` / `helptiny.txt` | 6.04 | Partly (our `cmd_help` falls through to `A:/help.txt`) | C | H | S (mostly data) | `cf2b869`, `b9c2731`, `docs/HELP_File_Format.md` |
| Print Screen / Ctrl-\ / `OPTION PRINTSCREEN` | 7.00 | No | H (key code + file write) | M | S | `dfffe2a`, `cd8582c`, `0684c45` |
| `LIST ALL #n`, `FILES #n` (listings to file/printer/serial) | 7.00 RC6 | No | C | L | S | V7 notes |
| `OPTION DISK SAVE` as a text diff from defaults | 6.03 | No (raw struct dump) | C | M | S | 6.03 notes |
| `OPTION PROFILING` (per-SUB times) | 6.03 | No | C | M | M | `docs/MMBasic_Performance_Guide.md` |
| ZMODEM SEND/RECEIVE | 7.00 RC0 | No (XMODEM only) | H (console) | M on device | M (~1.3k) | `fd1105e`, `813ffe5`, `0a1321f` |

### 3.3 Graphics

| Feature | Upstream | We have? | Port | Value | Effort | Refs |
|---|---|---|---|---|---|---|
| `FRAMEBUFFER WARPH` / `WARPV` (per-row/column offsets) | 8.00 b1 | No | C (core is plain C over 4/8/16 bpp; has `WARP_HOST_TEST`) | M–H games | S–M | `cb59e5e`, `docs/FRAMEBUFFER_WARP_Design.md` |
| `FRAMEBUFFER AFFINE` / `SPAN` (Mode-7 floors, rotation/zoom) | 8.00 b2 | No | C | M–H games | S–M | `125d09a`, `docs/FRAMEBUFFER_AFFINE_SPAN_Design.md` |
| `SAVE PNG`; RLE-compressed `SAVE IMAGE` BMP | 7.00 RC5 | No (we decode PNG only) | C | M | S (`PngEncoder.c` 292) | `ec6fd02` |
| PNG decoded a line at a time; crops large images | 7.00 | No | C | M | M | V7 notes |
| `TILEMAP LOAD file$, …` | 6.04 | No | C | M | S | `dba7552` |
| Shared `ClipRectangle` for all `DrawRectangle`s | 8.00 | Yes (bug 2.4) | C | M | M | `cd31f0b` |
| `GUI LISTBOX`, `GUI SLIDER`, `GUI CURSOR`, `CLICK()`; GUI fully touch/no-touch | 6.03 | No | H | M (`GUI CURSOR` makes GUI usable on the touchless PicoCalc) | M–L | `4df7e48`, `docs/GUI_LISTBOX_SLIDER_User_Manual.md` |
| Turtle graphics | ≤6.02 | No | C | M | M (~1.1k) | `graphics/Turtle.c` |
| Raycaster (`RAY`) | ≤6.02 | No | C | M | M (~1.7k) | `docs/Raycaster_User_Manual.md` |
| `MAX3D` 32 (was 8) | 6.04 | We have DRAW3D at 8 | C | L | XS | 6.04 notes |
| Bezier, Star/Astro, Bitstream, Fill, Mandelbrot | ≤6.02 | No | C | L | S each | Tier-2 of the old plan |
| `FRAMEBUFFER MERGE [col][,B]` with layer 2 | 6.04 | Older MERGE | D (VGA/HDMI) | L | — | — |
| PSRAM image slots 4–8 | 6.04 | No | H | L | M | 6.04 notes |
| Progressive JPEG | 8.00 | No | RP2350+PSRAM | L | S | `c9a1f9c` |
| 720x576 HDMI, 640x480@504 MHz | 8.00 | No | our `hdmi_rp2350` only | L | S | `6070ac0` |

### 3.4 Sound

| Feature | Upstream | We have? | Port | Value | Effort | Refs |
|---|---|---|---|---|---|---|
| `PLAY BBC SOUND` / `PLAY BBC ENVELOPE` (3 tone + noise channels, 16 envelopes, 100 Hz) | 6.04 | No | H (sits on the audio HAL) | H for games, every target incl. web | M (`AudioBBC.c` 583) | `e8fbb78`, `docs/PLAY_BBC_User_Manual.md` |
| `PLAY MODSAMPLE` rate, pan, `LOOP`, `CHANGE`, `STOP` | 8.00 b2 | Basic MODSAMPLE only | C (shared audio + hxcmod) | M | S (~250) | `264ccde` |
| `PLAY SAMPLE` with ADSR | ≤6.02 | No | H | M | M | `docs/PLAY_SAMPLE_User_Manual.md` |
| Fade-out over 5 ms when a sound is stopped (no click) | 8.00 b7 | No | C | L–M | XS | `67727c8` (#169) |
| Band-limited square/sawtooth `PLAY SOUND` | 6.04 | No | C | L | S | 6.04 notes |

### 3.5 PicoCalc-specific (upstream ships an official PicoMitePicoCalc firmware in V8)

Upstream's build is WebMite RP2350 plus the buffered ST7365P panel (320×320
RGB332, copied to the panel by core 1), PSRAM and the app loader, with its
settings fixed by `PicoCalcFixed()` at every boot: 436 MHz, panel SPI 72.7 MHz,
PSRAM 109 MHz on GP47, keyboard I2C at 400 kHz, SD pins. It targets RP2350B
modules with PSRAM (Pimoroni Pico Plus 2 W, Waveshare RP2350B-Plus-W) and finds
the radio pins at boot. Commits: `8cb7427`, `b3f78fb`, `2d3ab84`, `d603c5e`,
`e570a1d`, `9a1a8d7`; review in `docs/PicoCalc_Build_Review.md`.

| Item | Upstream | Ours | Gap |
|---|---|---|---|
| `KEYDOWN()` on the built-in keyboard | Held-key table (246 lines in `io/I2C.c`), `83fb7a5` | `hal_keyboard_ps2.c` reads `LocalKeyDown[]`, which only the matrix scanner writes, and that scanner isn't linked into PicoCalc builds → **KEYDOWN always 0** | Bug + feature |
| Keyboard poll cost | Non-blocking poll at 400 kHz, I2C lock against other users (`5a09dde`); was ~12% of core 0 before | 10 kHz (`port_load_overrides_picocalc.c:62`) and a blocking `uSec(1000)` per poll (`I2C.c:457`) | Performance |
| F11/F12 | Ctrl+Shift+F1/F2 (`570affa`) | None | Small |
| SHIFT+Left/Up codes `LEFTSEL` (&HA2), `UPSEL` (&HA4); Ctrl-C typed quickly no longer gives `c` | 6.04 | Not checked | Small |
| `OPTION TIMEZONE`, NTP clock set at boot | `59ffa24` | None | Small |
| WiFi + buffered panel together | Yes, at 436 MHz | `picocalc_wifi_rp2350` links `spi_lcd_mem332_stub.c` (no buffered panel) and caps at 252 MHz; `picocalc_rp2350` has mem332 + 396 MHz but no WiFi | M |
| >400 MHz | Flash writes in direct mode at their own clock (`a57f800`, ~250 lines); CYW43 PIO divider scaled to `clk_sys` | Capped at 396 (non-WiFi), 252 (WiFi); see memory note on CYW43 PIO divider | M |
| Faster file reads (bulk reads, ~78 lines in `FileIO.c`) | 8.00 | No | S |
| App loader | Yes (below) | No | L |

Things we still have that upstream does not: the FRUN bytecode VM on every
target, FASTGFX, the host/web/ANSI/stdio simulators, ESP32 and x86 ports.

### 3.6 Large subsystems

**Upstream's compiler ("Route B", V7, RP2350 only).** `OPTION COMPILE
ON|SHADOW|OFF`, effective at the next plain `RUN`. The tokenised program is
compiled to a stream of 16-bit wordcode records, one per statement, cached by
CRC in PSRAM or a hidden flash area. Each record's marker does the
between-statement work (interrupts, Ctrl-C, TRACE, ON ERROR SKIP). A statement
it can't compile becomes a fallback record that calls the original command
handler with the exact interpreter state, so programs never need to be fully
compilable. Variables, FOR/DO/GOSUB stacks and locals stay in the
interpreter's structures, so error lines, `ON ERROR`, `CHAIN` and interrupts
behave identically. `SHADOW` evaluates every compiled value a second time in
the interpreter and stops at the first bit that differs. Real programs run
1.4–5.2× faster (Elite 2.1×, PETSCII Robots 1.5×, torus 5.2×); a compiled
statement still costs ~890 cycles vs ~19 in C. Not compiled: PRINT, INPUT,
GOTO/GOSUB, DIM, MATH, SPRITE, string arrays, structure members, string
SELECT, string FUNCTIONs, CSUB calls, integer `^`, VAL in expressions. Design
docs: `docs/Interpreter_Performance_Plan.html`, `Interpreter_RouteB_Design.html`,
`Interpreter_RouteB_VM_Review.html`.

*Ours by comparison:* FRUN parses raw source in a separate front end
(`bc_source.c`) into stack bytecode with computed-goto dispatch and peephole
superinstructions, owns its own variable slots and frames, and bridges
unsupported commands via `OP_BRIDGE_CMD`. It runs on every target and gains
more on tight numeric loops (~3–10×), but at the cost of semantic drift (2.3).

*Worth borrowing:* a device-side SHADOW-style differential mode; compiled-
coverage counters (`MM.INFO(COMPILE)`); the interrupt-ready signalling
(`6c6fdd8`: sources set a pending flag instead of being polled every
statement; ~30% faster statement loops with SETTICK armed); the SUB/label/
line-number index (speeds GOTO/GOSUB/CALL by name and our bridge's
`FindSubFun`); a stack for locals (12–55% faster SUB calls); variables held in
the heap (~20 KB more heap on an RP2040). Upstream's save-time symbol
tokenising (21% faster) changes the token wire format across every port —
high risk, defer.

*Measured on the same programs (2026-12-07).* Upstream's own benchmark
kernels (`Bas/bench/phase1/macros/knivd_fixed.bas`, `julia_interp.bas`,
`Bas/bench/phase1/bench_subs0.bas`) run on our host build, with `MODE`, `MAP`,
`MM.INFO(HEAP)` and `STR$` format arguments stripped so the VM accepts them
(V7, V8). Checksums are identical in both engines.

| Program | Our interpreter | Our VM | Ratio | Upstream Route B (RP2350, its own notes) |
|---|---|---|---|---|
| knivd_fixed, 3000 outer passes | 1047 ms | 136 ms | 7.7× | — |
| julia 240×180 | 1388 ms | 111 ms | 12.5× | (PIXEL( is its only fallback) |
| `a%=b%` / array read / `SIN` / SUB call / FUNCTION call | 0.27 / 0.50 / 0.32 / 0.59 / 1.02 µs | 0.008 / 0.035 / 0.015 / 0.026 / 0.066 µs | 33× / 14× / 22× / 23× / 15× | — |
| landscape / torus / galaxy / reference / Elite / PoP / PETSCII | — | — | — | 3.7× / 5.2× / 3.2× / 2.2× / 2.1× / 1.4× / 1.5× |

Host ratios are not device ratios; an RP2350 run of the same kernels under
FRUN is needed for a like-for-like figure.

Route B's constraints for adoption: RP2350-only by design (on the RP2040 the
executor and the handlers it calls evict each other from the 16 KB XIP cache,
and compiled ran 29% *slower* than text — `core/Stream.h`); gated by
`#ifdef rp2350`, `PICOMITEWEB`, `STRUCTENABLED`, `USBKEYBOARD`, `USE_THREADS`
and others; requires the `Symbols.c` program-image format (identifiers stored
as 2–3 byte symbol ids with a table after the program); and reaches into
upstream's V7 interpreter internals (`getvalue` value splice via `T_VALUE`,
the label index, the locals stack, `findvar`). 5803 lines in `Stream.c`, 1055
in `Symbols.c`, hooks in `MMBasic.c`, `FileIO.c`, `MM_Misc.c`, `psram.c`,
`Thread.c`, `PicoMite.c`; 68 commits from 2026-09-24 to 2026-11-26.

**Save-time symbols** (V7.0.00b1, interpreter; `core/Symbols.c` 1055 +
`Symbols.h` 300; `e3298b9`, `9cdcfe8`, `b44dacc`, `317da5b`, `8d3ee25`,
`50ada44`, `dec1ad9`). When a program is stored in program memory, every
variable, SUB, FUNCTION and label name becomes a 2–3 byte symbol (introducer
bytes 0x04–0x07: program/library × short/long; 63 short + 3969 long
spellings), with a spelling table written after the program. At `RUN` the
interpreter builds tables linking each symbol to its variable, SUB or label
(~20 bytes per name, typically 3–5 KB of heap; PSRAM on RP2350), so names are
resolved directly instead of searched by spelling.

- *User-visible surface:* almost none. `LIST`, `EDIT` and `SAVE` show names
  exactly as typed, and files stay plain text. The only language item is
  `OPTION SYMBOLS OFF`: a directive on its own line at the top of a program
  (only blank lines, comments and `LIBRARY LOAD` may precede it; `Invalid at
  command prompt`, `Must be at the top of the program`) that skips building
  the tables to give their memory back. Out-of-memory errors no larger than
  the tables say `…: put OPTION SYMBOLS OFF first`. Program images saved by
  older firmware run without symbols.
- *Gain (with locals-on-stack and the heap hint, RP2040 VGA vs 6.03.01):*
  PETSCII Robots frame 64.7→54.6 ms, Solar eclipse 28→23 s; 36 micro
  benchmarks summed 844→666 µs (with `SYMBOLS OFF`: 880 µs); `GOSUB` 39→4.5 µs;
  SUB with six parameters and four LOCALs 122→89 µs.
- *Cost to us:* changes the program-memory format, so everything that reads
  stored programs must learn it: `tokenise`, `llist`/`LIST`, `EDIT`, `SAVE`,
  `AUTOSAVE`, flash slots, the library, `checkstring` (1742 call sites),
  `findvar`, the VM bridge's tokenised fragments, and host/web tooling.
  Upstream's code also assumes the per-line skip byte after `T_NEWLINE` that
  we lack, and places tables with RP2350 `#ifdef`s.
- *Gain to us:* plain `RUN` with `OPTION COMPILE OFF` only. FRUN compiles from
  source and resolves names to slots at compile time, which is what symbols
  do at run time.

**mmb2csub** (6.04): compiles one BASIC SUB/FUNCTION to a CSUB via the
CallTable (10–35× faster). Needs our CSUB CallTable to match upstream's
`PicoCFunctions.h` v2.3.0 (64-bit helpers, mem*, string routines, `PinVal`/
`PinPut`, 16 args on RP2350). Device-only; relevant only if we keep CSUB ABI
compatibility as a goal.

**Loadable `.app` programs** (V8). `RUN "x.app"` loads C/C++ into PSRAM
(`0x11000000`) and hands it ~85 firmware services. `misc/Loader.c` 2370 lines,
`misc/LoaderNet.c` 635, `loader/pmimg.h` 332 (MIT, 64-byte `PICOIMG` header,
word relocations, `struct cmm2_services` — CMM2 ports compile unchanged),
`tools/sdk/`. Tied to RP2350 + PSRAM: link base in PSRAM, PSP/PSPLIM context
switch, `fwdouble.S` borrows the firmware's doubles. Display support covers
HDMI and buffered panels (`video_mode(5,8)` points at the RGB332 framebuffer).
Upstream's app binaries could run on our PicoCalc RP2350 build if we reproduce
the services table exactly and back it with our HAL. Docs:
`docs/Loader_Plan.md`, `docs/Loader_Buffered_Panel_Note.md`,
`docs/PicoMite_App_User_Guide.md`. Apps: bbc, c64, cpm, curl, doom, heretic,
hexen, nes, scummvm, spectrum, sql, vt100, zip.

**USER modules** (V8, PC3): `USER LOAD x.mod` adds C commands/functions
(`misc/User.c` 327, `loader/pmuser.h` 138). Needs the loader.

**SQL** (V8): SQLite as `sql.mod` driven by `misc/SQL.c` (905) through
`loader/sqlmod.h` (57). ~2.6 MB PSRAM on device. On host/WASM we could back
`sqlmod.h` with real SQLite and skip the loader.

**Threads** (V8): `THREAD START n, sub`, stackful (8 KB default C stack on
PSP), switched between statements on a 1 ms slice. Per-thread: statement
pointers, for/do/gosub/error/sub stacks, local hash and slots, temp strings,
DATA pointer, error state, screen state; waits (PAUSE, INPUT, network) and
interrupt routing hooked. `core/Thread.c` 1745 + ~1.4k lines of hooks over 26
commits, intertwined with Route B internals. Context switch is ARM assembly;
every other target would need its own. Conflicts with our VM (own frames,
locals, loop stacks). Our `docs/background-tasks-plan.md` deliberately chose a
stackless design.

**SD card in 4-bit SDIO** (V8, RP2350, PIO1): `misc/SDIO.c` 1153. The
PicoCalc's card is wired for SPI, so not usable there.

**Device-only, out of scope for us:** Bluetooth (host, speakers, Classic
keyboards, COM7), USB CDC host, TinyUSB 0.21 rework, cameras (OV2640/OV5640/
OV7670), STEPPER/TMC22xx/G-code, ONESHOT, MEMORY SHARE, PicoMitePC3/Pico
Computer 2/Olimex RP2350pc, OPTION RADIO, I2CLCD, VGA222, PicoMiteMIN.
