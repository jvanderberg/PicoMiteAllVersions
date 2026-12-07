#!/usr/bin/env bash
#
# tools/check_ram_baseline.sh
#
# Compares per-target RAM usage (text + data + bss from arm-none-eabi-size)
# against committed baselines in tools/ram_baseline_<TARGET>.txt.
#
# Usage:
#   tools/check_ram_baseline.sh                # check all targets in build_all/
#   tools/check_ram_baseline.sh --capture      # capture current sizes as new baselines
#   tools/check_ram_baseline.sh --diff         # show delta from baseline (no fail)
#
# Each baseline file contains one line: "text data bss" (decimal).
# The gate has two checks:
#   - .bss must not grow more than 64 bytes without an explicit baseline
#     update (--capture). This catches accidental BSS bloat from new
#     globals while allowing minor fluctuations from compiler/SDK changes.
#   - The C heap reservation (.heap, sized by PICO_HEAP_SIZE) must end at
#     or below __HeapLimit, the end of main RAM. SDK 2.2.0's linker also
#     reports this; SDKs before it emit .heap as a non-allocated section
#     and link an overflowing reservation silently, leaving malloc less
#     than PICO_HEAP_SIZE, so the check does not rely on the linker.
#     --capture records no baseline for a target that fails it.
#
# Requires: arm-none-eabi-size and arm-none-eabi-nm on PATH, build_all/
# populated by buildall.sh.

set -euo pipefail

REPO_ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BASELINE_DIR="$REPO_ROOT/tools"
BUILD_ALL="$REPO_ROOT/build_all"
BSS_THRESHOLD=64  # bytes of BSS growth before failing

TARGETS=(
    PICO PICOUSB VGA VGAUSB WEB
    PICORP2350 PICOUSBRP2350 VGARP2350 VGAUSBRP2350
    HDMI HDMIUSB WEBRP2350
    VGAWIFIRP2350 DVIWIFIRP2350
    picocalc_rp2040 picocalc_wifi_rp2040
    picocalc_rp2350 picocalc_wifi_rp2350
)

mode="check"
if [[ "${1:-}" == "--capture" ]]; then
    mode="capture"
elif [[ "${1:-}" == "--diff" ]]; then
    mode="diff"
fi

fail=0
heap_fail=0

for t in "${TARGETS[@]}"; do
    elf="$BUILD_ALL/$t/PicoMite.elf"
    baseline="$BASELINE_DIR/ram_baseline_${t}.txt"

    if [[ ! -f "$elf" ]]; then
        if [[ "$mode" == "check" ]]; then
            printf '%-20s SKIP (no ELF — run buildall.sh first)\n' "$t"
        fi
        continue
    fi

    # Parse arm-none-eabi-size output: "   text	   data	    bss	    dec	    hex	filename"
    read -r cur_text cur_data cur_bss _ _ _ < <(arm-none-eabi-size "$elf" | tail -1)

    # .heap start + size vs __HeapLimit (all decimal).
    read -r heap_size heap_addr < <(arm-none-eabi-size -A -d "$elf" | awk '$1 == ".heap" { print $2, $3 }')
    heap_limit=$((16#$(arm-none-eabi-nm "$elf" | awk '$3 == "__HeapLimit" { print $1 }')))
    heap_over=$(( heap_addr + heap_size - heap_limit ))
    if (( heap_over > 0 )); then
        printf '%-20s FAIL: C heap reservation (%d bytes) overflows RAM by %d bytes\n' "$t" "$heap_size" "$heap_over"
        heap_fail=1
        continue
    fi

    if [[ "$mode" == "capture" ]]; then
        echo "$cur_text $cur_data $cur_bss" > "$baseline"
        printf '%-20s captured: text=%s data=%s bss=%s\n' "$t" "$cur_text" "$cur_data" "$cur_bss"
        continue
    fi

    if [[ ! -f "$baseline" ]]; then
        printf '%-20s NO BASELINE (run --capture to create)\n' "$t"
        if [[ "$mode" == "check" ]]; then
            fail=1
        fi
        continue
    fi

    read -r base_text base_data base_bss < "$baseline"
    delta_text=$(( cur_text - base_text ))
    delta_data=$(( cur_data - base_data ))
    delta_bss=$(( cur_bss - base_bss ))

    if [[ "$mode" == "diff" ]]; then
        printf '%-20s text=%+d  data=%+d  bss=%+d\n' "$t" "$delta_text" "$delta_data" "$delta_bss"
        continue
    fi

    # check mode
    if (( delta_bss > BSS_THRESHOLD )); then
        printf '%-20s FAIL: bss grew by %+d bytes (threshold %d)\n' "$t" "$delta_bss" "$BSS_THRESHOLD"
        printf '    baseline: text=%s data=%s bss=%s\n' "$base_text" "$base_data" "$base_bss"
        printf '    current:  text=%s data=%s bss=%s\n' "$cur_text" "$cur_data" "$cur_bss"
        fail=1
    else
        printf '%-20s OK (bss %+d, RAM free after heap %d)\n' "$t" "$delta_bss" "$(( -heap_over ))"
    fi
done

if [[ "$mode" == "check" ]]; then
    echo
    if [[ $heap_fail -ne 0 ]]; then
        echo "RAM check FAILED: the C heap reservation (PICO_HEAP_SIZE) does not fit in RAM."
        echo "Free RAM or lower that port's PICO_HEAP_SIZE; --capture does not fix this."
    fi
    if [[ $fail -ne 0 ]]; then
        echo "RAM baseline check FAILED. Run 'tools/check_ram_baseline.sh --capture' to update."
    fi
    if [[ $heap_fail -ne 0 || $fail -ne 0 ]]; then
        exit 1
    fi
    echo "RAM baseline check passed."
fi
exit 0
