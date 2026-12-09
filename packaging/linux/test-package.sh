#!/bin/sh
# Tries the release downloads on a Linux distribution (run as root in a container of it):
#   packaging/linux/test-package.sh <dist dir> [screenshot dir]
# Installs only Xvfb and the basics a desktop has, then: the .deb (apt systems) and the
# AppImage each run usearch-cli (index, search, count) and the window under Xvfb
# (X11, the platform the packages use), which saves a screenshot once indexing is done.
set -eu
DIST="$(cd "$1" && pwd)"
SHOTS="${2:-}"
. /etc/os-release
NAME_ID="${ID}-${VERSION_ID:-rolling}"
echo "=== $PRETTY_NAME ($(uname -m)) ==="

if command -v apt-get >/dev/null; then
  export DEBIAN_FRONTEND=noninteractive
  case "$ID ${VERSION_ID:-}" in
    "debian 10" | "debian 11")
      # End of life: packages are only on the archive now.
      echo "deb http://archive.debian.org/debian $VERSION_CODENAME main" > /etc/apt/sources.list
      rm -f /etc/apt/sources.list.d/*
      echo 'Acquire::Check-Valid-Until "false";' > /etc/apt/apt.conf.d/99archive
      ;;
  esac
  apt-get update -q >/dev/null
  apt-get install -y -q --no-install-recommends xvfb xauth fonts-dejavu-core file >/dev/null
elif command -v dnf >/dev/null; then
  dnf -q -y install xorg-x11-server-Xvfb xauth dejavu-sans-fonts fontconfig file libX11-xcb >/dev/null
elif command -v zypper >/dev/null; then
  zypper -q -n install xvfb-run xorg-x11-server-Xvfb dejavu-fonts fontconfig file libX11-xcb1 >/dev/null
elif command -v pacman >/dev/null; then
  pacman -Sy --noconfirm --needed xorg-server-xvfb xorg-xauth ttf-dejavu fontconfig file libx11 >/dev/null
fi

ARCH="$(uname -m)"
case "$ARCH" in x86_64) DEBARCH=amd64 ;; aarch64) DEBARCH=arm64 ;; esac
DATA="$(mktemp -d)"
mkdir -p "$DATA/music" "$DATA/docs/old"
echo a > "$DATA/music/song one.flac"
echo b > "$DATA/docs/report.txt"
echo c > "$DATA/docs/old/report.txt"
export HOME="$DATA/home" XDG_RUNTIME_DIR="$DATA/run"
mkdir -p "$HOME" "$XDG_RUNTIME_DIR"
chmod 700 "$XDG_RUNTIME_DIR"

check() { # <label> <usearch-cli> <usearch>
  echo "--- $1"
  "$2" --version
  [ "$("$2" --root "$DATA" --db "$DATA/$1.db" --count report)" = 2 ] || { echo "count failed"; exit 1; }
  "$2" --root "$DATA" --db "$DATA/$1.db" 'ext:flac' | grep -q 'song one.flac'
  shot="$DATA/$1.png"
  Xvfb :91 -screen 0 1280x800x24 >/dev/null 2>&1 &
  xpid=$!
  sleep 2
  DISPLAY=:91 timeout 60 "$3" --no-elevate --fresh --profile pkgtest --root "$DATA" --search report --screenshot "$shot"
  kill "$xpid"
  wait "$xpid" 2>/dev/null || true
  [ -s "$shot" ] || { echo "no screenshot"; exit 1; }
  file "$shot"
  if [ -n "$SHOTS" ]; then cp "$shot" "$SHOTS/$NAME_ID-$1.png"; fi
}

if command -v apt-get >/dev/null; then
  apt-get install -y -q "$DIST"/usearch_*_linux_"$DEBARCH".deb >/dev/null
  check deb /usr/bin/usearch-cli /usr/bin/usearch
fi
# A copy: the download may be read-only, and artifacts lose the executable bit.
cp "$(ls "$DIST"/usearch_*_linux_"$ARCH".AppImage)" "$DATA/usearch.AppImage"
APPIMAGE="$DATA/usearch.AppImage"
chmod +x "$APPIMAGE"
export APPIMAGE_EXTRACT_AND_RUN=1 # containers have no FUSE
# The AppImage starts the window; its usearch-cli is tried from the unpacked copy.
(cd "$DATA" && "$APPIMAGE" --appimage-extract >/dev/null)
check appimage "$DATA/squashfs-root/usr/bin/usearch-cli" "$APPIMAGE"
echo "=== $PRETTY_NAME: OK ==="
