#!/bin/bash
# run_fidelity_tests.sh — run the interpreter/VM fidelity corpus.
#
# Each tests/fidelity/*.bas file targets one gap from
# docs/compiler-update-plan.md (C1-C22) or docs/upstream-trueup/survey.md
# (V1-V11) and carries a header:
#
#   ' GAP: <id> <description>
#   ' STATUS: open | fixed
#   ' FIX: <plan and phase expected to close it>
#
# Every test runs in compare mode (both engines, outputs must match, BASIC
# assertions must hold). An `open` test is expected to fail and a `fixed`
# test to pass. The runner fails when a fixed test fails (a regression) or
# an open test passes (flip its STATUS to fixed).
#
# Usage:
#   ./run_fidelity_tests.sh             run the corpus
#   ./run_fidelity_tests.sh -q          omit engine output for expected failures
#
# Exit code: 0 when every test matches its STATUS, 1 otherwise.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

export MMBASIC_HOST_DATE=${MMBASIC_HOST_DATE:-02-01-2024}
export MMBASIC_HOST_TIME=${MMBASIC_HOST_TIME:-03:04:05}

BINARY=${BINARY:-./build/mmbasic_test}
TEST_TIMEOUT=${TEST_TIMEOUT:-10}
QUIET=0
[ "${1:-}" = "-q" ] && QUIET=1

if [ ! -x "$BINARY" ]; then
    echo "Binary not found. Building..."
    ./build.sh || exit 1
fi

header_field() {
    sed -n "s/^' $2: *//p" "$1" | head -1
}

run_with_timeout() {
    local out="$1"
    shift
    "$BINARY" "$@" > "$out" 2>&1 &
    local pid=$!
    local ticks=0
    while kill -0 "$pid" 2>/dev/null; do
        sleep 0.1
        ticks=$((ticks + 1))
        if [ "$ticks" -ge $((TEST_TIMEOUT * 10)) ]; then
            kill -9 "$pid" 2>/dev/null
            wait "$pid" 2>/dev/null
            echo "--- HUNG after ${TEST_TIMEOUT}s ---" >> "$out"
            return 124
        fi
    done
    wait "$pid"
}

open_failing=0
fixed_passing=0
unexpected=0
REPORT=""

echo "MMBasic Fidelity Corpus"
echo "======================="
echo ""
printf "  %-36s %-5s %-6s %-10s %s\n" "TEST" "GAP" "STATUS" "RESULT" "FIX"

for f in tests/fidelity/*.bas; do
    [ -f "$f" ] || continue
    name=$(basename "$f" .bas)
    gap=$(header_field "$f" GAP | awk '{print $1}')
    status=$(header_field "$f" STATUS)
    fix=$(header_field "$f" FIX)
    run_args=$(sed -n '1s/^.*RUN_ARGS: //p' "$f")
    extra=()
    [ -n "$run_args" ] && read -r -a extra <<< "$run_args"

    if [ "$status" != "open" ] && [ "$status" != "fixed" ]; then
        printf "  %-36s %-5s %-6s %-10s %s\n" "$name" "$gap" "?" "BAD HEADER" "STATUS must be open or fixed"
        unexpected=$((unexpected + 1))
        continue
    fi

    tmp=$(mktemp)
    run_with_timeout "$tmp" "$f" ${extra[@]+"${extra[@]}"}
    ec=$?
    if [ $ec -eq 0 ]; then
        result="pass"
    elif [ $ec -eq 124 ]; then
        result="hung"
    elif [ $ec -gt 128 ]; then
        result="SIG$(kill -l $((ec - 128)) 2>/dev/null || echo $((ec - 128)))"
    else
        result="fail"
    fi

    verdict=""
    if [ "$status" = "fixed" ] && [ "$result" = "pass" ]; then
        fixed_passing=$((fixed_passing + 1))
    elif [ "$status" = "open" ] && [ "$result" != "pass" ]; then
        open_failing=$((open_failing + 1))
    elif [ "$status" = "fixed" ]; then
        verdict="REGRESSED"
    else
        verdict="NOW PASSES - set STATUS: fixed"
    fi

    shown="$result"
    [ -n "$verdict" ] && shown="$result !"
    printf "  %-36s %-5s %-6s %-10s %s\n" "$name" "$gap" "$status" "$shown" "$fix"

    if [ -n "$verdict" ]; then
        unexpected=$((unexpected + 1))
        REPORT="${REPORT}\n--- $name: $verdict ---\n$(cat "$tmp")\n"
    elif [ "$QUIET" = 0 ] && [ "$result" != "pass" ]; then
        REPORT="${REPORT}\n--- $name ($gap, open) ---\n$(grep -v '^$' "$tmp" | tail -12)\n"
    fi
    rm -f "$tmp"
done

echo ""
echo "Fixed: $fixed_passing passing.  Open: $open_failing failing as expected.  Unexpected: $unexpected"

if [ -n "$REPORT" ]; then
    echo ""
    echo "Details:"
    echo -e "$REPORT"
fi

[ "$unexpected" -eq 0 ]
