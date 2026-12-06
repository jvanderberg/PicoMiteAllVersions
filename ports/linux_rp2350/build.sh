#!/bin/sh
# Build MMBasic for native RP2350 Linux: ports/linux_rp2350/mmbasic.
#
# With the board's ATRANS toolchain (arm-atrans-linux-musleabi-gcc) on PATH
# this is just make. Otherwise make runs in the rp2350-native-linux
# project's Docker image, with the toolchain from its work volume
# (atrans/run-build.sh toolchain builds it there):
#   RP2350_BUILD_IMAGE   the image   (default rp2350-native-build)
#   RP2350_WORK_VOLUME   the volume  (default rp2350-native-work)
#
#   ./build.sh            build
#   ./build.sh clean      remove the build
set -e
cd "$(dirname "$0")"
repo=$(cd ../.. && pwd)

if command -v arm-atrans-linux-musleabi-gcc >/dev/null 2>&1; then
    exec make -j"$(nproc 2>/dev/null || sysctl -n hw.ncpu)" "$@"
fi

image=${RP2350_BUILD_IMAGE:-rp2350-native-build}
volume=${RP2350_WORK_VOLUME:-rp2350-native-work}
docker image inspect "$image" >/dev/null 2>&1 || {
    echo "No arm-atrans-linux-musleabi-gcc on PATH and no Docker image $image." >&2
    echo "Build the toolchain in rp2350-native-linux (atrans/run-build.sh toolchain)." >&2
    exit 1
}
exec docker run --rm --user "$(id -u):$(id -g)" \
    -v "$volume:/work:ro" -v "$repo:/src" -w /src/ports/linux_rp2350 \
    "$image" sh -c 'PATH=/work/atrans-br/host/bin:$PATH make -j"$(nproc)" "$@"' make "$@"
