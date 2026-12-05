#!/bin/bash
# Local Windows build: run from any shell with
#   C:/msys64/usr/bin/env MSYSTEM=UCRT64 /usr/bin/bash -l /c/Users/Harry/USearch/build-ucrt64.sh [test]
set -e
cd "$(dirname "$0")"
cmake -S . -B build-ucrt -G Ninja -DCMAKE_BUILD_TYPE=Release > build-ucrt-configure.log 2>&1 || { cat build-ucrt-configure.log; exit 1; }
cmake --build build-ucrt -j 24
# Put Qt and the UCRT64 runtime next to the exes, so they run from anywhere:
# an elevated (admin) relaunch gets the system PATH, where the msys64 mingw64 bin folder
# (a different Qt build) may come first and break with "entry point not found".
windeployqt6 --release --no-translations --no-system-d3d-compiler --no-opengl-sw build-ucrt/usearch.exe > build-ucrt-deploy.log 2>&1
for dll in $(ldd build-ucrt/usearch.exe build-ucrt/usearch-cli.exe | awk '/\/ucrt64\// {print $3}' | sort -u); do
  cp -u "$dll" build-ucrt/
done
if [ "$1" = "test" ]; then
  ctest --test-dir build-ucrt --output-on-failure
fi
