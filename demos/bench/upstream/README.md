# Upstream benchmark kernels

Copied unchanged (line endings normalised to LF) from
[UKTailwind/PicoMite](https://github.com/UKTailwind/PicoMite) at `105ffce`:

| File | Upstream path |
|---|---|
| `bench_micro.bas` | `Bas/bench/bench_micro.bas` |
| `bench_subs0.bas` | `Bas/bench/phase1/bench_subs0.bas` |
| `julia_interp.bas` | `Bas/bench/phase1/macros/julia_interp.bas` |
| `knivd_fixed.bas` | `Bas/bench/phase1/macros/knivd_fixed.bas` |
| `solar_eclipse.bas` | `Bas/solar_eclipse.bas` |

`ports/host_native/run_benchmarks.sh` runs them through the interpreter and
the VM. Its header lists the edits it makes to a temporary copy for host
runs, all outside the timed regions. Keep these files identical to upstream
so device timings compare with upstream's published figures.

`solar_eclipse.bas` reference inputs, in order: `12,1,2000` / `39,40,36` /
`-104,57,12` / `1644` / `30`. Expected Julian days: 2451904.14541560,
.19690359 and .25420764.
