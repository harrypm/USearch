#!/bin/sh
# Builds USearch-<version>-<arch>.AppImage from an installed tree.
#   packaging/linux/build-appimage.sh <build dir> <version> <out dir>
# Uses linuxdeploy + linuxdeploy-plugin-qt (bundles Qt and its plugins).
# CI containers have no FUSE, so the tools run in extract-and-run mode.
set -eu
VERSION="$2"
mkdir -p "$3"
# Absolute paths: linuxdeploy runs from a temporary folder.
BUILD="$(cd "$1" && pwd)"
OUT="$(cd "$3" && pwd)"
ARCH="$(uname -m)" # x86_64 or aarch64
WORK="$(mktemp -d)"
APPDIR="$WORK/AppDir"

DESTDIR="$APPDIR" cmake --install "$BUILD" --prefix /usr

TOOLS="${USEARCH_TOOLS:-$WORK/tools}"
mkdir -p "$TOOLS"
for t in linuxdeploy linuxdeploy-plugin-qt; do
  if [ ! -x "$TOOLS/$t-$ARCH.AppImage" ]; then
    curl -fsSL -o "$TOOLS/$t-$ARCH.AppImage" \
      "https://github.com/linuxdeploy/$t/releases/download/continuous/$t-$ARCH.AppImage"
    chmod +x "$TOOLS/$t-$ARCH.AppImage"
  fi
done
export PATH="$TOOLS:$PATH"
export APPIMAGE_EXTRACT_AND_RUN=1
export QMAKE="${QMAKE:-$(command -v qmake6 || echo /usr/lib/qt6/bin/qmake)}"
export LDAI_OUTPUT="$OUT/usearch_${VERSION}_linux_${ARCH}.AppImage"
export OUTPUT="$LDAI_OUTPUT"
mkdir -p "$OUT"

cd "$WORK"
"$TOOLS/linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" \
  --executable "$APPDIR/usr/bin/usearch" \
  --executable "$APPDIR/usr/bin/usearch-cli" \
  --desktop-file "$APPDIR/usr/share/applications/usearch.desktop" \
  --icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/usearch.png" \
  --plugin qt --output appimage
ls -l "$LDAI_OUTPUT"
rm -rf "$WORK"
