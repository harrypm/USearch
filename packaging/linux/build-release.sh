#!/bin/sh
# Builds, tests and packages the Linux release in the AlmaLinux 8 container:
#   packaging/linux/build-release.sh <out dir> [build dir]
# Run packaging/linux/setup-el8.sh first. Local use, from the source folder:
#   podman run --rm -v "$PWD:/src" -w /src almalinux:8 sh -c \
#     'sh packaging/linux/setup-el8.sh && sh packaging/linux/build-release.sh dist'
set -eu
OUT="$1"
BUILD="${2:-build-release}"
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
QT_PREFIX="${QT_PREFIX:-/opt/qt6}"
export QT_PREFIX
. /opt/rh/gcc-toolset-12/enable
export PATH="${VENV:-/opt/venv}/bin:$PATH"
VERSION="$(sed -nE 's/^project\(USearch VERSION ([0-9.]+).*/\1/p' "$SRC/CMakeLists.txt")"

cmake -S "$SRC" -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release \
  -DCMAKE_PREFIX_PATH="$QT_PREFIX" \
  -DOPENSSL_INCLUDE_DIR=/usr/include/openssl3 \
  -DOPENSSL_CRYPTO_LIBRARY="$(ls /usr/lib64/libcrypto.so.3)" \
  -DUSEARCH_RELEASE_PACKAGE=ON -DUSEARCH_PREFER_XCB=ON
cmake --build "$BUILD"
ctest --test-dir "$BUILD" --output-on-failure
sh "$SRC/packaging/linux/package.sh" "$BUILD" "$VERSION" "$OUT"
