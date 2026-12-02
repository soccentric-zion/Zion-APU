#!/usr/bin/env bash
# Cross-build zion-apud for aarch64. flatc must run on the build host, so it is taken from PATH
# (the dev container installs it); the FlatBuffers headers are header-only and arch independent.
set -eu
HERE=$(cd "$(dirname "$0")/.." && pwd)
command -v aarch64-linux-gnu-g++ >/dev/null || {
    echo "aarch64-linux-gnu-g++ not found (install g++-aarch64-linux-gnu)" >&2
    exit 1
}
FLATC=${FLATC_EXECUTABLE:-$(command -v flatc || true)}
[ -n "$FLATC" ] || {
    echo "flatc not found: set FLATC_EXECUTABLE" >&2
    exit 1
}
cmake -S "$HERE" -B "$HERE/build-aarch64" \
    -DCMAKE_TOOLCHAIN_FILE="$HERE/cmake/toolchain-aarch64.cmake" \
    -DZION_APU_BUILD_TESTS=OFF -DZION_APU_FETCH_DEPS=OFF -DFLATC_EXECUTABLE="$FLATC" \
    -DFLATBUFFERS_INCLUDE_DIR="${FLATBUFFERS_INCLUDE_DIR:-/usr/local/include}" -DCMAKE_BUILD_TYPE=Release
cmake --build "$HERE/build-aarch64" -j"$(nproc)"
file "$HERE/build-aarch64/app/zion-apud" "$HERE/build-aarch64/app/zion-apuctl"
