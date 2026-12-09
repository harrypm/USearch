#!/bin/sh
# Builds the self-contained Linux downloads from a build of USearch:
#   packaging/linux/package.sh <build dir> <version> <out dir>
# Makes usearch_<version>_linux_<x86_64|aarch64>.AppImage and
#       usearch_<version>_linux_<amd64|arm64>.deb
#
# Both carry the same folder: the programs, Qt (QT_PREFIX, from setup-el8.sh) and every
# library they need, except the basic system libraries every Linux desktop has (C library,
# libstdc++, X11/xcb, fontconfig, freetype, zlib); see the excludelist of linuxdeploy.
# Run it in the AlmaLinux 8 container (glibc 2.28), so the result runs on older systems too.
# The .deb installs that folder as /opt/usearch, with usearch and usearch-cli in /usr/bin.
set -eu
VERSION="$2"
mkdir -p "$3"
# Absolute paths: linuxdeploy runs from a temporary folder.
BUILD="$(cd "$1" && pwd)"
OUT="$(cd "$3" && pwd)"
SRC="$(cd "$(dirname "$0")/../.." && pwd)"
QT_PREFIX="${QT_PREFIX:-/opt/qt6}"
ARCH="$(uname -m)" # x86_64 or aarch64
case "$ARCH" in
  x86_64) DEBARCH=amd64 ;;
  aarch64) DEBARCH=arm64 ;;
  *) echo "unsupported architecture $ARCH"; exit 1 ;;
esac
WORK="$(mktemp -d)"
APPDIR="$WORK/AppDir"

DESTDIR="$APPDIR" cmake --install "$BUILD" --prefix /usr

TOOLS="${USEARCH_TOOLS:-$WORK/tools}"
mkdir -p "$TOOLS"
fetch() { # <file> <url>
  if [ ! -x "$TOOLS/$1" ]; then
    curl -fsSL -o "$TOOLS/$1" "$2"
    chmod +x "$TOOLS/$1"
  fi
}
for t in linuxdeploy linuxdeploy-plugin-qt; do
  fetch "$t-$ARCH.AppImage" "https://github.com/linuxdeploy/$t/releases/download/continuous/$t-$ARCH.AppImage"
done
fetch "appimagetool-$ARCH.AppImage" \
  "https://github.com/AppImage/appimagetool/releases/download/continuous/appimagetool-$ARCH.AppImage"
export PATH="$TOOLS:$PATH"
# Containers have no FUSE: the tools unpack themselves instead of mounting.
export APPIMAGE_EXTRACT_AND_RUN=1
export QMAKE="$QT_PREFIX/bin/qmake"
export LD_LIBRARY_PATH="$QT_PREFIX/lib${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
# offscreen: lets --screenshot and scripts run without a display.
export EXTRA_PLATFORM_PLUGINS="libqoffscreen.so"

# Qt's TLS backend (update checks over HTTPS) loads OpenSSL at run time, so linuxdeploy
# cannot see it: bundle libssl next to libcrypto (which usearch links) explicitly.
SSL="$(ls /usr/lib64/libssl.so.3 2>/dev/null || ls /usr/lib/*/libssl.so.3 | head -n1)"

cd "$WORK"
"$TOOLS/linuxdeploy-$ARCH.AppImage" --appdir "$APPDIR" \
  --executable "$APPDIR/usr/bin/usearch" \
  --executable "$APPDIR/usr/bin/usearch-cli" \
  --library "$SSL" \
  --desktop-file "$APPDIR/usr/share/applications/usearch.desktop" \
  --icon-file "$APPDIR/usr/share/icons/hicolor/256x256/apps/usearch.png" \
  --plugin qt

# libstdc++ and libgcc_s come from the system: every distribution this runs on has a
# newer one, and a bundled old copy would be loaded in its place.
rm -f "$APPDIR"/usr/lib/libstdc++.so* "$APPDIR"/usr/lib/libgcc_s.so*
# The bundled libdbus pulls in libsystemd, libgcrypt and libmount, which need libuuid and
# libgpg-error; linuxdeploy leaves those two to the system, but they are bundled too
# (they need only the C library), so nothing beyond the list below has to be installed.
for lib in libuuid.so.1 libgpg-error.so.0; do
  if grep -qs "$lib" "$APPDIR"/usr/lib/*.so*; then
    cp -L "$(ls /usr/lib64/$lib /lib64/$lib 2>/dev/null | head -n1)" "$APPDIR/usr/lib/$lib"
  fi
done

# Icons. The AppImage's own icon (file managers, AppImageLauncher, appimaged) is .DirIcon,
# a PNG; the top-level icon must match Icon= in the desktop file. The full hicolor set
# (16-512 px PNGs and the SVG) stays in usr/share/icons for desktop integration.
rm -f "$APPDIR"/usearch.svg "$APPDIR"/usearch.png "$APPDIR"/.DirIcon
cp "$APPDIR/usr/share/icons/hicolor/256x256/apps/usearch.png" "$APPDIR/usearch.png"
ln -s usearch.png "$APPDIR/.DirIcon"

# Nothing in the folder may need a library that is neither bundled nor on every system.
# Each allowed library is listed with the Debian package that has it (.deb Depends).
ALLOWED='libc.so.6 libm.so.6 libpthread.so.0 libdl.so.2 librt.so.1 libresolv.so.2 ld-linux-x86-64.so.2 ld-linux-aarch64.so.1
libstdc++.so.6 libgcc_s.so.1 libfontconfig.so.1 libfreetype.so.6 libz.so.1
libX11.so.6 libX11-xcb.so.1 libxcb.so.1 libexpat.so.1'
missing=""
for f in $(find "$APPDIR/usr" -type f \( -name '*.so*' -o -perm -u+x \)); do
  file -b "$f" | grep -q '^ELF' || continue
  for lib in $(objdump -p "$f" | awk '/NEEDED/ {print $2}'); do
    [ -e "$APPDIR/usr/lib/$lib" ] && continue
    echo "$ALLOWED" | tr ' ' '\n' | grep -qxF "$lib" && continue
    missing="$missing $(basename "$f"):$lib"
  done
done
if [ -n "$missing" ]; then
  echo "Not bundled and not a basic system library:$missing" >&2
  exit 1
fi
# The newest C library and libstdc++ versions anything in the folder asks for.
echo "Needs at most: $(find "$APPDIR/usr" -type f -name '*.so*' -o -type f -path '*/bin/*' | xargs objdump -T 2>/dev/null |
  grep -oE '(GLIBC|GLIBCXX)_[0-9.]+' | sort -uV | awk -F_ '{v[$1]=$0} END {for (k in v) printf "%s ", v[k]}')"

# AppImage (static runtime: no libfuse2 needed on the user's system).
APPIMAGE="$OUT/usearch_${VERSION}_linux_${ARCH}.AppImage"
ARCH="$ARCH" VERSION="$VERSION" "$TOOLS/appimagetool-$ARCH.AppImage" --no-appstream "$APPDIR" "$APPIMAGE"
ls -l "$APPIMAGE"

# .deb: the same folder as /opt/usearch, built with plain ar and tar (no dpkg on EL8).
DEB="$WORK/deb"
mkdir -p "$DEB/opt" "$DEB/usr/bin" "$DEB/usr/share/applications" "$DEB/usr/share/doc/usearch" "$DEB/DEBIAN"
cp -a "$APPDIR/usr" "$DEB/opt/usearch"
mv "$DEB/opt/usearch/share/icons" "$DEB/usr/share/icons"
mv "$DEB/opt/usearch/share/applications/usearch.desktop" "$DEB/usr/share/applications/"
rm -rf "$DEB/opt/usearch/share"
ln -s ../../opt/usearch/bin/usearch "$DEB/usr/bin/usearch"
ln -s ../../opt/usearch/bin/usearch-cli "$DEB/usr/bin/usearch-cli"
{
  echo "USearch $VERSION, GPL-2.0-or-later. Source: https://github.com/harrypm/USearch"
  echo "/opt/usearch/lib holds Qt (LGPL-3.0, https://www.qt.io) and the libraries it needs, under their own licenses."
  echo
  cat "$SRC/LICENSE"
} > "$DEB/usr/share/doc/usearch/copyright"
SIZE="$(du -sk --exclude=DEBIAN "$DEB" | cut -f1)"
cat > "$DEB/DEBIAN/control" <<EOF
Package: usearch
Version: $VERSION
Architecture: $DEBARCH
Maintainer: harrypm <https://github.com/harrypm/USearch>
Installed-Size: $SIZE
Depends: libc6 (>= 2.28), libstdc++6 (>= 8), libgcc-s1 | libgcc1, libfontconfig1, libfreetype6, zlib1g, libx11-6, libx11-xcb1, libxcb1
Recommends: libdbus-1-3
Section: utils
Priority: optional
Homepage: https://github.com/harrypm/USearch
Description: Instant file name search (Universal Search)
 Searches file and folder names as you type, with live index updates
 (inotify), an Everything-style query language, pinned favourites and a
 duplicate finder. Self-contained: brings its own Qt in /opt/usearch.
EOF
(cd "$DEB" && find usr opt -type f -exec md5sum {} + > DEBIAN/md5sums)
echo "2.0" > "$WORK/debian-binary"
tar -C "$DEB/DEBIAN" --owner=0 --group=0 -czf "$WORK/control.tar.gz" .
tar -C "$DEB" --owner=0 --group=0 --exclude=./DEBIAN -cJf "$WORK/data.tar.xz" .
DEBFILE="$OUT/usearch_${VERSION}_linux_${DEBARCH}.deb"
rm -f "$DEBFILE"
(cd "$WORK" && ar rcD "$DEBFILE" debian-binary control.tar.gz data.tar.xz)
ls -l "$DEBFILE"

cd /
rm -rf "$WORK"
