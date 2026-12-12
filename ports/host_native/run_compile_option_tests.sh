#!/bin/bash
# run_compile_option_tests.sh — OPTION COMPILE, RUN through the VM, and
# MM.INFO(COMPILE).
#
# Each tests/compile_option/*.bas file runs once, by default with
# --run-compiled (RUN under OPTION COMPILE ON). Header lines:
#
#   ' MODE: <mmbasic_test flags>       run mode instead of --run-compiled
#   ' EXPECT_COMPILE: <text>           MM.INFO(COMPILE) after the run starts
#                                      with <text>
#   ' EXPECT_OUTPUT: <text>            the output contains <text> (repeatable)
#   ' EXPECT_ERROR: <text>             the run fails with <text> in its output
#
# Without EXPECT_ERROR the run must succeed. Output is shown for every failure.
#
# Exit code: 0 if every test passes, 1 otherwise.

set -u
SCRIPT_DIR="$(cd "$(dirname "$0")" && pwd)"
cd "$SCRIPT_DIR"

export MMBASIC_HOST_DATE=${MMBASIC_HOST_DATE:-02-01-2024}
export MMBASIC_HOST_TIME=${MMBASIC_HOST_TIME:-03:04:05}

BINARY=${BINARY:-./build/mmbasic_test}
TEST_TIMEOUT=${TEST_TIMEOUT:-10}

if [ ! -x "$BINARY" ]; then
    echo "Binary not found. Building..."
    ./build.sh || exit 1
fi

header_values() {
    sed -n "s/^' $2: *//p" "$1"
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

passed=0
failed=0

echo "OPTION COMPILE tests"
echo "===================="
echo ""

for f in tests/compile_option/*.bas; do
    [ -f "$f" ] || continue
    name=$(basename "$f" .bas)
    mode=$(header_values "$f" MODE | head -1)
    [ -n "$mode" ] || mode="--run-compiled"
    expect_compile=$(header_values "$f" EXPECT_COMPILE | head -1)
    expect_error=$(header_values "$f" EXPECT_ERROR | head -1)

    out=$(mktemp)
    # shellcheck disable=SC2086 # MODE may hold more than one flag
    run_with_timeout "$out" "$f" $mode
    ec=$?
    problems=""

    if [ -n "$expect_error" ]; then
        [ "$ec" -ne 0 ] || problems="${problems}  expected an error, run succeeded\n"
        grep -qF -- "$expect_error" "$out" || problems="${problems}  missing error text: $expect_error\n"
    elif [ "$ec" -ne 0 ]; then
        problems="${problems}  exit code $ec\n"
    fi
    if [ -n "$expect_compile" ]; then
        got=$(sed -n 's/^MM.INFO(COMPILE): //p' "$out" | tail -1)
        case "$got" in
        "$expect_compile"*) ;;
        *) problems="${problems}  MM.INFO(COMPILE) is '$got', expected '$expect_compile'\n" ;;
        esac
    fi
    while IFS= read -r want; do
        [ -n "$want" ] || continue
        grep -qF -- "$want" "$out" || problems="${problems}  missing output: $want\n"
    done < <(header_values "$f" EXPECT_OUTPUT)

    if [ -z "$problems" ]; then
        printf "  %-40s PASS\n" "$name"
        passed=$((passed + 1))
    else
        printf "  %-40s FAIL\n" "$name"
        printf "%b" "$problems"
        echo "  --- output ($mode) ---"
        sed 's/^/  | /' "$out"
        failed=$((failed + 1))
    fi
    rm -f "$out"
done

echo ""
echo "Results: $passed passed, $failed failed"
[ "$failed" -eq 0 ]
