#!/bin/sh
# Builds USearch.app for one macOS architecture and zips it.
#   packaging/macos/build-app.sh <x86_64|arm64|universal> <version> <Qt prefix> <out dir>
# Qt's official macOS binaries hold both architectures, so every variant builds
# on one Mac. The single-architecture apps have the other slice removed (lipo),
# then everything is ad-hoc signed: Apple silicon refuses to run unsigned code.
# Tests run for the variants this Mac can execute.
set -eu
VARIANT="$1"
VERSION="$2"
QT="$3"
OUT="$4"
case "$VARIANT" in
  x86_64|arm64) ARCHS="$VARIANT" ;;
  universal) ARCHS="x86_64;arm64" ;;
  *) echo "unknown variant $VARIANT"; exit 1 ;;
esac
HOST="$(uname -m)"
TESTS=OFF
case "$VARIANT" in universal|"$HOST") TESTS=ON ;; esac

BUILD="build-macos-$VARIANT"
cmake -S . -B "$BUILD" -G Ninja -DCMAKE_BUILD_TYPE=Release -DCMAKE_PREFIX_PATH="$QT" \
  -DCMAKE_OSX_ARCHITECTURES="$ARCHS" -DCMAKE_OSX_DEPLOYMENT_TARGET=12.0 -DUSEARCH_BUILD_TESTS=$TESTS \
  -DUSEARCH_RELEASE_PACKAGE=ON -DUSEARCH_MACOS_VARIANT="$VARIANT"
cmake --build "$BUILD"
if [ "$TESTS" = ON ]; then
  ctest --test-dir "$BUILD" --output-on-failure
fi

STAGE="$BUILD/stage"
rm -rf "$STAGE"
mkdir -p "$STAGE"
cp -R "$BUILD/usearch.app" "$STAGE/USearch.app"
APP="$STAGE/USearch.app"
cp "$BUILD/usearch-cli" "$APP/Contents/MacOS/"
"$QT/bin/macdeployqt" "$APP" -executable="$APP/Contents/MacOS/usearch-cli"

if [ "$VARIANT" != universal ]; then
  find "$APP" -type f | while read -r f; do
    if lipo -info "$f" 2>/dev/null | grep -q "Architectures in the fat file"; then
      lipo -thin "$VARIANT" "$f" -output "$f.thin" && mv "$f.thin" "$f"
    fi
  done
fi
codesign --force --deep --sign - "$APP"
codesign --verify --deep --strict "$APP"
lipo -info "$APP/Contents/MacOS/usearch"
lipo -info "$APP/Contents/Frameworks/QtCore.framework/Versions/A/QtCore"
if [ "$TESTS" = ON ]; then
  "$APP/Contents/MacOS/usearch-cli" --version
fi

mkdir -p "$OUT"
ditto -c -k --keepParent "$APP" "$OUT/usearch_${VERSION}_macos_${VARIANT}.app.zip"
ls -l "$OUT"
