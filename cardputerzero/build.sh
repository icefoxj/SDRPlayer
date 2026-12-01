#!/usr/bin/env bash
# Builds SP-01 for the M5Stack CardputerZero (Debian on a Raspberry Pi CM0,
# arm64) and its .deb, on any Linux with an aarch64 cross compiler:
#
#   sudo apt install g++-aarch64-linux-gnu make curl bzip2 dpkg-dev
#   cardputerzero/build.sh        -> cardputerzero/build/sp01, build/sp01-sdr-player_<ver>_arm64.deb
#
# The dongle driver is built from source and linked in statically, so the
# binary needs nothing installed on the device and does not depend on its
# glibc version:
#   libusb 1.0.30                                (LGPL-2.1+)
#   librtlsdr, RTL-SDR Blog fork, pinned commit  (GPL-2.0+; knows the V4)
# Both are checked against their SHA-256 before use.
#
# CXX=g++ builds a host binary instead (no .deb): `build/host/sp01 --selftest`.
# NO_RTLSDR=1 leaves the driver out (demo only; no downloads).
set -euo pipefail

here="$(cd "$(dirname "$0")" && pwd)"
root="$(cd "$here/.." && pwd)"
core="$root/core/src"
CXX="${CXX:-aarch64-linux-gnu-g++}"
case "$CXX" in
    aarch64-linux-gnu-g++) CC=aarch64-linux-gnu-gcc; STRIP=aarch64-linux-gnu-strip; host=aarch64-linux-gnu
                           arch=arm64; cpu="-mcpu=cortex-a53" ;;
    *)                     CC="${CC:-gcc}"; STRIP=strip; host=""; arch=host; cpu="" ;;
esac
out="$here/build"
[ "$arch" = host ] && out="$here/build/host"
version="$(tr -d '\r' < "$core/version.h" | sed -n 's/^#define SP01_VERSION "\(.*\)"/\1/p')"
mkdir -p "$out"

# ---------------------------------------------------------------- the driver
LIBUSB_VER=1.0.30
LIBUSB_SHA=fea36f34f9156400209595e300840767ab1a385ede1dc7ee893015aea9c6dbaf
RTLSDR_COMMIT=aed0ea19f3a273370a13c9009b96313c75d54c7b   # rtlsdrblog/rtl-sdr-blog master, 2026-03-22
RTLSDR_SHA=53d070b234507bd0eaa25ee2ec7b4e69d93a038ccf970c1390ad84162d3da5e1

deps="$here/build/deps"          # downloads, shared by both architectures
prefix="$out/prefix"             # built libraries for this architecture
rtl_flags=()
rtl_libs=()
if [ "${NO_RTLSDR:-0}" = 1 ]; then
    rtl_flags=(-DSP01_NO_RTLSDR)
else
    mkdir -p "$deps"
    fetch(){   # url file sha256
        if [ ! -f "$deps/$2" ]; then
            curl -fsSL -o "$deps/$2.part" "$1"
            mv "$deps/$2.part" "$deps/$2"
        fi
        echo "$3  $deps/$2" | sha256sum -c --quiet - || { echo "checksum mismatch: $2" >&2; rm -f "$deps/$2"; exit 1; }
    }
    fetch "https://github.com/libusb/libusb/releases/download/v$LIBUSB_VER/libusb-$LIBUSB_VER.tar.bz2" \
          "libusb-$LIBUSB_VER.tar.bz2" "$LIBUSB_SHA"
    fetch "https://github.com/rtlsdrblog/rtl-sdr-blog/archive/$RTLSDR_COMMIT.tar.gz" \
          "rtl-sdr-blog-$RTLSDR_COMMIT.tar.gz" "$RTLSDR_SHA"

    # Built in a Linux temp directory (configure is slow and fussy on a
    # Windows drive under WSL), installed into $prefix
    if [ ! -f "$prefix/lib/libusb-1.0.a" ] || [ ! -f "$prefix/lib/librtlsdr.a" ]; then
        work="$(mktemp -d)"
        tar -xjf "$deps/libusb-$LIBUSB_VER.tar.bz2" -C "$work"
        (cd "$work/libusb-$LIBUSB_VER" && \
            CC="$CC" ./configure ${host:+--host=$host} --prefix="$prefix" --disable-udev --enable-static \
                --disable-shared --disable-examples-build --disable-tests-build >/dev/null && \
            make -j"$(nproc)" >/dev/null && make install >/dev/null)
        tar -xzf "$deps/rtl-sdr-blog-$RTLSDR_COMMIT.tar.gz" -C "$work"
        src="$work/rtl-sdr-blog-$RTLSDR_COMMIT"
        mkdir -p "$prefix/include" "$prefix/lib" "$work/obj"
        # librtlsdr: the library sources only; the kernel's DVB driver is
        # detached at open when it holds the dongle
        for f in librtlsdr tuner_e4k tuner_fc0012 tuner_fc0013 tuner_fc2580 tuner_r82xx; do
            "$CC" -O2 -fPIC -w -Drtlsdr_STATIC -DDETACH_KERNEL_DRIVER=1 -I"$src/include" \
                -I"$prefix/include/libusb-1.0" -c "$src/src/$f.c" -o "$work/obj/$f.o"
        done
        ar rcs "$prefix/lib/librtlsdr.a" "$work"/obj/*.o
        cp "$src/include/rtl-sdr.h" "$src/include/rtl-sdr_export.h" "$prefix/include/"
        cp "$src/COPYING" "$prefix/COPYING.librtlsdr" 2>/dev/null || true
        cp "$work/libusb-$LIBUSB_VER/COPYING" "$prefix/COPYING.libusb" 2>/dev/null || true
        rm -rf "$work"
    fi
    rtl_flags=(-Drtlsdr_STATIC -I"$prefix/include")
    rtl_libs=("$prefix/lib/librtlsdr.a" "$prefix/lib/libusb-1.0.a")
fi

# ---------------------------------------------------------------- the app
# -O3 and the relaxed float rules let GCC vectorise the FIR dot products
# (NEON on the Cortex-A53); no -ffast-math: NaN and infinity stay defined
echo "SP-01 $version for the CardputerZero ($arch), with $CXX"
"$CXX" -std=gnu++14 -O3 $cpu -fno-math-errno -fno-trapping-math -fassociative-math -fno-signed-zeros \
    -Wall -Wextra -Wno-unused-parameter -Wno-format-truncation \
    -DSP01_VERSION="\"$version\"" -I"$core" "${rtl_flags[@]}" \
    "$core"/*.cpp "$here"/src/*.cpp "${rtl_libs[@]}" \
    -static -pthread -o "$out/sp01"

if [ "$arch" = host ]; then
    echo "host build: $out/sp01"
    exit 0
fi
"$STRIP" "$out/sp01"

# ---------------------------------------------------------------- the .deb
# The binary, the launcher entry and its icon under the launcher's root
# (/usr/share/APPLaunch), a udev rule so the user can open the dongle, and
# the DVB driver blacklisted. Staged in a Linux temp directory: dpkg-deb
# refuses the 777 permissions of a Windows drive under WSL.
stage="$(mktemp -d)"
trap 'rm -rf "$stage"' EXIT
pkg="$stage/deb"
app="$pkg/usr/share/APPLaunch"
mkdir -p "$pkg/DEBIAN" "$app/bin" "$app/applications" "$app/share/images" "$pkg/etc/udev/rules.d" \
         "$pkg/etc/modprobe.d" "$pkg/usr/share/doc/sp01-sdr-player"
install -m 0755 "$out/sp01" "$app/bin/sp01"
install -m 0644 "$here/packaging/sp01.desktop" "$app/applications/sp01.desktop"
install -m 0644 "$here/packaging/sp01_100.png" "$app/share/images/sp01_100.png"
install -m 0644 "$here/packaging/60-sp01-rtlsdr.rules" "$pkg/etc/udev/rules.d/60-sp01-rtlsdr.rules"
install -m 0644 "$here/packaging/sp01-blacklist-dvb.conf" "$pkg/etc/modprobe.d/sp01-blacklist-dvb.conf"
install -m 0644 "$here/packaging/copyright" "$pkg/usr/share/doc/sp01-sdr-player/copyright"
install -m 0755 "$here/packaging/postinst" "$pkg/DEBIAN/postinst"
printf '/etc/udev/rules.d/60-sp01-rtlsdr.rules\n/etc/modprobe.d/sp01-blacklist-dvb.conf\n' > "$pkg/DEBIAN/conffiles"
sed "s/@VERSION@/$version/" "$here/packaging/control" > "$pkg/DEBIAN/control"
deb="$out/sp01-sdr-player_${version}_arm64.deb"
dpkg-deb --build --root-owner-group "$pkg" "$deb" >/dev/null
ls -l "$out/sp01" "$deb"
