#!/usr/bin/env bash
#
# tools/setup_pico_sdk.sh — the one Pico SDK every device build uses.
#
# The version is pinned in tools/pico_sdk_version.txt. CI and local builds
# both use a stock checkout of exactly that tag, with the submodule commits
# the tag records. Nothing in the SDK tree is patched.
#
# Usage:
#   tools/setup_pico_sdk.sh [DIR]        Clone the pinned SDK into DIR (default:
#                                        the path --default-path prints) unless
#                                        it is already there, verify it, and
#                                        print its path.
#   tools/setup_pico_sdk.sh --check DIR  Verify DIR is the pinned, unmodified
#                                        SDK. Exit 1 with the reason if not.
#   tools/setup_pico_sdk.sh --default-path
#                                        Print the default checkout path:
#                                        $PICOMITE_PICO_SDK_DIR, else
#                                        ${XDG_CACHE_HOME:-~/.cache}/picomite/pico-sdk-<version>.
#
# cmake/pico_sdk_pin.cmake calls this at configure time: it fetches the
# default checkout if it is missing and runs --check on whichever SDK the
# build uses.

set -euo pipefail

root="$(cd "$(dirname "$0")/.." && pwd)"
version="$(tr -d '[:space:]' < "$root/tools/pico_sdk_version.txt")"
commit="$(tr -d '[:space:]' < "$root/tools/pico_sdk_commit.txt")"
repo_url="https://github.com/raspberrypi/pico-sdk.git"

default_path() {
    if [[ -n "${PICOMITE_PICO_SDK_DIR:-}" ]]; then
        printf '%s\n' "$PICOMITE_PICO_SDK_DIR"
    else
        printf '%s\n' "${XDG_CACHE_HOME:-$HOME/.cache}/picomite/pico-sdk-$version"
    fi
}

# check DIR — prints the problem and returns 1 if DIR is not the pinned SDK.
check() {
    local dir="$1" ver_file major minor rev found status
    ver_file="$dir/pico_sdk_version.cmake"
    if [[ ! -f "$ver_file" ]]; then
        echo "error: $dir is not a Pico SDK (no pico_sdk_version.cmake)" >&2
        return 1
    fi
    major=$(sed -n 's/.*set(PICO_SDK_VERSION_MAJOR \([0-9]*\)).*/\1/p' "$ver_file")
    minor=$(sed -n 's/.*set(PICO_SDK_VERSION_MINOR \([0-9]*\)).*/\1/p' "$ver_file")
    rev=$(sed -n 's/.*set(PICO_SDK_VERSION_REVISION \([0-9]*\)).*/\1/p' "$ver_file")
    found="$major.$minor.$rev"
    if [[ "$found" != "$version" ]]; then
        echo "error: Pico SDK at $dir is $found; this tree pins $version (tools/pico_sdk_version.txt)" >&2
        return 1
    fi
    local head prefix modules
    if ! prefix=$(git -C "$dir" rev-parse --show-prefix 2>/dev/null) || [[ -n "$prefix" ]] ||
       ! head=$(git -C "$dir" rev-parse --verify HEAD 2>/dev/null) || [[ "$head" != "$commit" ]]; then
        echo "error: expected a Pico SDK $version Git checkout at $commit in $dir" >&2
        return 1
    fi
    if [[ ! -f "$dir/pico_sdk_init.cmake" || ! -f "$dir/src/CMakeLists.txt" ]] ||
       [[ "$(git -C "$dir" config --bool core.sparseCheckout || true)" == true ]]; then
        echo "error: incomplete Pico SDK checkout at $dir" >&2
        return 1
    fi
    if ! status=$(git -C "$dir" status --porcelain --untracked-files=no --ignore-submodules=none) ||
       [[ -n "$status" ]]; then
        echo "error: Pico SDK at $dir differs from stock $version: $status" >&2
        return 1
    fi
    if ! modules=$(git -C "$dir" submodule status --recursive) || [[ -z "$modules" ]] ||
       grep -q '^[-+U]' <<< "$modules"; then
        echo "error: Pico SDK submodules missing or at the wrong revision in $dir" >&2
        return 1
    fi
    return 0
}

fix_hint() {
    echo "Build without -DPICO_SDK_PATH and PICOMITE_PICO_SDK_DIR to use the pinned" >&2
    echo "checkout (CMake fetches it), or point them at a clone made by this script." >&2
}

case "${1:-}" in
    --default-path)
        default_path
        exit 0
        ;;
    --check)
        [[ $# -eq 2 ]] || { echo "usage: $0 --check DIR" >&2; exit 2; }
        if ! check "$2"; then
            fix_hint
            exit 1
        fi
        exit 0
        ;;
    -h | --help)
        sed -n '3,23p' "$0" | sed 's/^# \{0,1\}//'
        exit 0
        ;;
esac

dir="${1:-$(default_path)}"
if [[ ! -e "$dir" ]]; then
    mkdir -p "$(dirname "$dir")"
    tmp="$dir.partial.$$"
    trap 'rm -rf "$tmp"' EXIT
    echo "Fetching Pico SDK $version into $dir ..." >&2
    git -c advice.detachedHead=false clone --quiet --depth 1 --branch "$version" "$repo_url" "$tmp"
    git -C "$tmp" submodule update --quiet --init --recursive --depth 1
    mv "$tmp" "$dir"
    trap - EXIT
fi
check "$dir"
printf '%s\n' "$dir"
