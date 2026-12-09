#!/bin/sh
# Prepares an AlmaLinux 8 (glibc 2.28) container for building the Linux release packages:
#   packaging/linux/setup-el8.sh
# Installs the compiler and libraries, CMake and Ninja (pip), and builds Qt (qtbase only)
# into $QT_PREFIX unless it is already there (CI caches that folder).
#
# Why build Qt: the release AppImage and .deb bring their own Qt, and everything they
# bundle must run on old systems. Prebuilt Qt is built on newer distributions
# (Qt 6.8.3 for arm64 needs glibc 2.38), so Qt is built here, on glibc 2.28, for both
# x86_64 and aarch64. The result runs on Debian 10, Ubuntu 20.04, RHEL 8 and anything newer.
set -eu
QT_VERSION="${QT_VERSION:-6.8.3}"
QT_SHA256="${QT_SHA256:-56001b905601bb9023d399f3ba780d7fa940f3e4861e496a7c490331f49e0b80}"
QT_PREFIX="${QT_PREFIX:-/opt/qt6}"
VENV="${VENV:-/opt/venv}"

dnf -q -y install epel-release dnf-plugins-core
dnf config-manager --set-enabled powertools
# gcc-toolset-12: C++17/20 compiler whose newer libstdc++ parts are linked statically, so
# the programs only need the system libstdc++ of GCC 8 (every distribution since 2018).
# openssl3 (EPEL): AES-256 for the encrypted index, and Qt's TLS backend (bundled).
dnf -q -y install \
  gcc-toolset-12-gcc-c++ gcc-toolset-12-binutils python3.11 perl \
  git curl file xz tar findutils binutils patchelf desktop-file-utils \
  openssl3 openssl3-devel zlib-devel dbus-devel \
  fontconfig-devel freetype-devel libX11-devel libX11-xcb libxcb-devel \
  libxkbcommon-devel libxkbcommon-x11-devel \
  xcb-util-devel xcb-util-wm-devel xcb-util-image-devel xcb-util-keysyms-devel \
  xcb-util-renderutil-devel xcb-util-cursor-devel \
  xorg-x11-server-Xvfb

if [ ! -x "$VENV/bin/cmake" ]; then
  python3.11 -m venv "$VENV"
  "$VENV/bin/pip" install -q --upgrade pip
  "$VENV/bin/pip" install -q cmake ninja
fi
export PATH="$VENV/bin:$PATH"

if [ -x "$QT_PREFIX/bin/qmake" ] && [ -f "$QT_PREFIX/.usearch-qt-$QT_VERSION" ]; then
  echo "Qt $QT_VERSION already built in $QT_PREFIX"
  exit 0
fi

. /opt/rh/gcc-toolset-12/enable
WORK="$(mktemp -d)"
cd "$WORK"
TARBALL="qtbase-everywhere-src-$QT_VERSION.tar.xz"
curl -fsSL -o "$TARBALL" \
  "https://download.qt.io/archive/qt/${QT_VERSION%.*}/$QT_VERSION/submodules/$TARBALL"
echo "$QT_SHA256  $TARBALL" | sha256sum -c -
tar xf "$TARBALL"
mkdir build
cd build
# A Widgets-only Qt for the xcb platform (X11, and XWayland on Wayland desktops):
#  - no OpenGL, Vulkan, EGL: the window is drawn in software, no GL drivers needed
#  - D-Bus and OpenSSL are loaded at run time (nothing to link against on the user's system)
#  - bundled PCRE2, HarfBuzz, libpng, libjpeg; no ICU, GLib or GTK
"../qtbase-everywhere-src-$QT_VERSION/configure" -prefix "$QT_PREFIX" -release -opensource -confirm-license \
  -nomake examples -nomake tests \
  -xcb -bundled-xcb-xinput -xkbcommon -fontconfig -system-freetype \
  -qt-harfbuzz -qt-pcre -qt-libpng -qt-libjpeg -system-zlib \
  -no-opengl -no-feature-vulkan -no-egl -no-eglfs -no-gbm -no-kms -no-linuxfb -no-directfb \
  -no-icu -no-glib -no-gtk -no-libudev -no-mtdev -no-tslib -no-evdev -no-libinput \
  -no-feature-sql -no-feature-printsupport -no-feature-brotli -no-zstd \
  -dbus-runtime -openssl-runtime \
  -- -DOPENSSL_INCLUDE_DIR=/usr/include/openssl3 \
     -DOPENSSL_CRYPTO_LIBRARY=/usr/lib64/libcrypto.so.3 \
     -DOPENSSL_SSL_LIBRARY=/usr/lib64/libssl.so.3
cmake --build . --parallel
cmake --install .
touch "$QT_PREFIX/.usearch-qt-$QT_VERSION"
cd /
rm -rf "$WORK"
echo "Qt $QT_VERSION built in $QT_PREFIX"
