#!/bin/bash
# Local Windows build: run from any shell with
#   C:/msys64/usr/bin/env MSYSTEM=UCRT64 /usr/bin/bash -l /c/Users/Harry/USearch/build-ucrt64.sh [test]
set -e
cd "$(dirname "$0")"
cmake -S . -B build-ucrt -G Ninja -DCMAKE_BUILD_TYPE=Release > build-ucrt-configure.log 2>&1 || { cat build-ucrt-configure.log; exit 1; }
cmake --build build-ucrt -j 24
if [ "$1" = "test" ]; then
  ctest --test-dir build-ucrt --output-on-failure
fi
