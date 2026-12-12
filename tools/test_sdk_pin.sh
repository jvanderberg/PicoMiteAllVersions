#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
sdk=$(tools/setup_pico_sdk.sh --default-path)
tools/setup_pico_sdk.sh --check "$sdk"
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
cp "$sdk/pico_sdk_version.cmake" "$tmp/"
reject() {
    if tools/setup_pico_sdk.sh --check "${2:-$tmp}" >/dev/null 2>&1; then
        echo "Accepted $1" >&2
        failed=1
    fi
}
failed=0
reject "a version header alone"
git -C "$tmp" init -q
git -C "$tmp" add pico_sdk_version.cmake
git -C "$tmp" -c user.name=test -c user.email=test@example.org commit -qm "unrelated SDK"
reject "a different commit with the pinned version"
git -c advice.detachedHead=false clone -q --no-recurse-submodules "$sdk" "$tmp/partial"
reject "the pinned commit without submodules" "$tmp/partial"
exit "$failed"
