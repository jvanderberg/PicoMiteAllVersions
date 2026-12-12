#!/bin/bash
# run_benchmarks.sh — time the benchmark kernels under the interpreter and the VM.
#
# Kernels:
#   demos/bench/upstream/*.bas   upstream's Bas/bench kernels (see the README there)
#   demos/bench/sieve.bas        our VM benchmark (BASIC sieve)
#   demos/bench/sieveasm.bas     the same sieve with an '!ASM inner loop (VM only)
#
# Each kernel runs through `mmbasic_test --interp` and `--vm` REPEAT times;
# the table shows the fastest run. Times are host microseconds per measured
# unit (upstream BENCH lines) or milliseconds for whole-program kernels.
#
# Host adaptation. The kernels are run from a temporary copy with these
# edits, all outside the timed regions:
#   - Val(MM.Info(CPUSPEED)) / 1000000  -> 1   (the cycles column is then
#     microseconds; a host has no fixed clock)
#   - MM.Info(HEAP)                     -> 1000000   (sizes the unused
#     profiler table)
#   - Str$(x, 0, n) in PRINT lines      -> Str$(x)   (report formatting)
#   - a `Mode n` line is commented out: host has no MODE command and its
#     display is fixed at 320x240, which every kernel accepts
#   - julia's colour table: `map maximite` is commented out and
#     `mp%(i%) = map(i%)` becomes `mp%(i%) = i%` (host has no MAP); the
#     timed PIXEL calls are unchanged, only the colours differ
# Timed code is never edited: a kernel the VM cannot compile shows the
# compile error instead of a number.
#
# Usage:
#   ./run_benchmarks.sh                 all kernels, REPEAT=3
#   REPEAT=1 ./run_benchmarks.sh knivd  only kernels whose name contains "knivd"
#
# Exit code: 0 when every kernel the interpreter can run produced numbers.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
REPO_ROOT="$(cd "$SCRIPT_DIR/../.." && pwd)"
cd "$SCRIPT_DIR"

BINARY=${BINARY:-./build/mmbasic_test}
REPEAT=${REPEAT:-3}
TIMEOUT_MS=${TIMEOUT_MS:-600000}
FILTER="${1:-}"

if [ ! -x "$BINARY" ]; then
    echo "Binary not found. Building..."
    ./build.sh || exit 1
fi

WORK=$(mktemp -d)
trap '[ -n "${KEEP:-}" ] || rm -rf "$WORK"; [ -n "${KEEP:-}" ] && echo "kept $WORK"' EXIT

# solar_eclipse reference inputs (upstream Bas/bench/README.md). INPUT ends
# a line on LF in the test binary.
SOLAR_KEYS='12,1,2000\n39,40,36\n-104,57,12\n1644\n30\n'

adapt() {
    sed -E \
        -e 's#Val\(MM\.Info\(CPUSPEED\)\) / 1000000#1#' \
        -e 's#MM\.Info\(HEAP\)#1000000#g' \
        -e '/^[[:space:]]*Print/s#, 0, [0-9]+\)#)#g' \
        -e "s#^(Mode [0-9]+)\$#' \\1 (host: no MODE command)#" \
        -e "s#^(map maximite)\$#' \\1 (host: no MAP command)#" \
        -e 's#= map\(i%\)#= i%#' \
        "$1" > "$2"
}

# Print "name value" pairs for one run's output.
extract() {
    local clean="$WORK/extract.txt"
    tr -d '\r' < "$1" > "$clean"
    # upstream: BENCH <name> <us_per_unit> <cycles_per_unit>
    sed -n 's/^BENCH \(.*\) \([-0-9.eE+]*\) [-0-9.eE+]*$/\1|\2/p' "$clean" |
        sed 's/ /_/g; s/|/ /'
    # solar_eclipse: Time taken : <tab> <seconds> <tab> Seconds
    awk '/Time taken/ { for (i = 1; i <= NF; i++) if ($i ~ /^[0-9.]+$/) { printf "total_ms %.1f\n", $i * 1000; exit } }' "$clean"
    # sieve*: elapsed <ms>ms
    awk 'tolower($0) ~ /^elapsed/ { for (i = 1; i <= NF; i++) { v = $i; sub(/ms$/, "", v); if (v ~ /^[0-9.]+$/) { printf "elapsed_ms %s\n", v; exit } } }' "$clean"
}

run_kernel() {
    local src="$1" engine="$2" outdir="$3"
    local name
    name=$(basename "$src" .bas)
    local prog="$WORK/$name.bas"
    adapt "$src" "$prog"
    local keys=()
    [ "$name" = "solar_eclipse" ] && keys=(--keys "$SOLAR_KEYS")
    local r best_file=""
    for r in $(seq "$REPEAT"); do
        local out="$outdir/$name.$engine.$r"
        "$BINARY" "$prog" "--$engine" --timeout-ms "$TIMEOUT_MS" ${keys[@]+"${keys[@]}"} > "$out" 2>&1
        echo $? > "$out.rc"
    done
}

kernels=()
for f in "$REPO_ROOT"/demos/bench/upstream/*.bas "$REPO_ROOT/demos/bench/sieve.bas" "$REPO_ROOT/demos/bench/sieveasm.bas"; do
    [ -f "$f" ] || continue
    if [ -n "$FILTER" ] && [[ "$(basename "$f")" != *"$FILTER"* ]]; then continue; fi
    kernels+=("$f")
done

echo "MMBasic benchmark kernels (host, best of $REPEAT)"
echo "Binary: $BINARY"
echo ""
printf "%-16s %-44s %12s %12s %8s\n" "KERNEL" "MEASURE" "INTERP" "VM" "I/VM"

fail=0
for src in "${kernels[@]}"; do
    name=$(basename "$src" .bas)
    for engine in interp vm; do
        run_kernel "$src" "$engine" "$WORK"
    done

    # best (minimum) value per measure and engine
    for engine in interp vm; do
        : > "$WORK/$name.$engine.vals"
        for r in $(seq "$REPEAT"); do
            out="$WORK/$name.$engine.$r"
            [ "$(cat "$out.rc")" = "0" ] || continue
            extract "$out" >> "$WORK/$name.$engine.vals"
        done
        sort -k1,1 -k2,2g "$WORK/$name.$engine.vals" | awk '!seen[$1]++' > "$WORK/$name.$engine.best"
    done

    measures=$(cut -d' ' -f1 "$WORK/$name.interp.best" "$WORK/$name.vm.best" | awk '!seen[$0]++')
    if [ -z "$measures" ]; then
        printf "%-16s %-44s %12s %12s\n" "$name" "(no result)" "-" "-"
    fi
    for m in $measures; do
        iv=$(awk -v m="$m" '$1 == m { print $2 }' "$WORK/$name.interp.best")
        vv=$(awk -v m="$m" '$1 == m { print $2 }' "$WORK/$name.vm.best")
        ratio="-"
        if [ -n "$iv" ] && [ -n "$vv" ]; then
            ratio=$(awk -v a="$iv" -v b="$vv" 'BEGIN { if (b > 0) printf "%.2f", a / b; else print "-" }')
        fi
        printf "%-16s %-44s %12s %12s %8s\n" "$name" "$m" "${iv:--}" "${vv:--}" "$ratio"
    done

    for engine in interp vm; do
        out="$WORK/$name.$engine.1"
        rc=$(cat "$out.rc")
        if [ "$rc" != "0" ]; then
            why=$(grep -E "Error|Timed Out" "$out" | head -1)
            printf "%-16s   %-6s did not run: %s\n" "" "$engine" "${why:-exit $rc}"
            if [ "$engine" = "interp" ] && [ "$name" != "sieveasm" ]; then fail=1; fi
        fi
    done
done

exit $fail
