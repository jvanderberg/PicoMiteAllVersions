# Interpreter/VM fidelity corpus

Acceptance tests for `docs/compiler-update-plan.md`. Each file targets one
gap, C1–C20 from the plan or V1–V9 from `docs/upstream-trueup/survey.md` §2.3,
and runs in compare mode: both engines must succeed, print the same output
and pass the BASIC assertions in the file.

Run with `ports/host_native/run_fidelity_tests.sh`. `tools/validate_all.sh`
runs it as a gate.

## Header

```
' GAP: <id> <one-line description>
' STATUS: open | fixed
' FIX: <plan and phase expected to close it>
```

An `open` test must fail and a `fixed` test must pass; anything else fails
the runner. When a change closes a gap, set its test to `STATUS: fixed` in
the same commit. A `RUN_ARGS:` comment on line 1 is honoured as in
`run_tests.sh`.

## Writing a test

- Assert the expected value in BASIC with `Error "..."`, so a bug shared by
  both engines still fails.
- After `On Error Ignore`/`Skip`, copy `MM.Errno`/`MM.ErrMsg$` into
  variables, then `On Error Clear` and `On Error Abort` before asserting.
  Otherwise an armed SKIP can swallow the assertion, and a leftover
  `MM.ErrMsg$` counts as a failure in the harness.
- End with `Print "ok"`.

## Gaps without a test

| Gap | Why | Test lands with |
|---|---|---|
| C4 | Local arrays are aliased, so a bridged SORT or element write already reaches the VM. The unsynced case is a bridged REDIM of a local array, and the interpreter cannot REDIM a local either. | Phase 4, when locals move to shared storage |
| C10 | No bridged statement changes the VM's control flow today. GOTO, GOSUB, loops and blocks compile natively; `CALL` and `EXECUTE` run their target to completion inside the bridge; `IRETURN` bridges but cannot run until interrupts work under FRUN (C1). See `docs/vm-command-coverage.md`. | Phase 3 (IRETURN, with C1) or Phase 5 |
| C12 | Every program that fails to compile today is a compiler bug with its own test (V5–V8, C8). A generic test needs a way to force one statement to fall back. | Phase 5 |
| C13 | Bridge cost is a performance gap, measured by the benchmark harness. | Phase 0 benchmark harness |

V2 is covered by `c06_bridged_function_error_skip.bas`.
