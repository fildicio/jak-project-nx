#!/usr/bin/env bash
# Build the FFmpeg that Jak X links on the Switch (AI-assisted).
#
# Why: devkitPro's switch-ffmpeg is configured with --enable-gpl, so a published NRO that links it
# falls under the GPL. This is the same source and the same devkitPro patches without the GPL parts
# (= LGPL 2.1 or later) and with only what the movies need: MPEG-1/2 and PS2 IPU video.
#
# Usage: scripts/switch/build-ffmpeg-lgpl.sh      (needs Docker; about a minute)
# Result: build-deps/ffmpeg-switch/{include,lib}, which game/CMakeLists.txt picks up by itself.
# FFMPEG_SRC_DIR=<dir> uses files that are already downloaded.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/../.." && pwd)"
OUT="$ROOT/build-deps/ffmpeg-switch"
IMAGE="${IMAGE:-devkitpro/devkita64:latest}"
VER=7.1
PATCHES=https://raw.githubusercontent.com/devkitPro/pacman-packages/master/switch/ffmpeg

SRC="${FFMPEG_SRC_DIR:-}"
if [[ -z "$SRC" ]]; then
  SRC="$(mktemp -d)"
  trap 'rm -rf "$SRC"' EXIT
  curl -sfL -o "$SRC/ffmpeg-$VER.tar.xz" "https://ffmpeg.org/releases/ffmpeg-$VER.tar.xz"
  curl -sfL -o "$SRC/ffmpeg-$VER.patch" "$PATCHES/ffmpeg-$VER.patch"
  curl -sfL -o "$SRC/tls.patch" "$PATCHES/tls.patch"
fi
(cd "$SRC" && shasum -a 256 -c - <<SUMS
40973d44970dbc83ef302b0609f2e74982be2d85916dd2ee7472d30678a7abe6  ffmpeg-$VER.tar.xz
1792380b992e3554a4abcddf0d7b395bfd8c118ac7c6e38c8f2fb0d39753a390  ffmpeg-$VER.patch
57ea7ec8ed26d13d3172d0fd589b7883d22f0c180d50b7434fcc73fb2b3ab7d7  tls.patch
SUMS
)

mkdir -p "$OUT"
docker run --rm -v "$SRC:/src:ro" -v "$OUT:/out" "$IMAGE" bash -ec '
  mkdir /tmp/b && cd /tmp/b && tar xf /src/ffmpeg-'$VER'.tar.xz && cd ffmpeg-'$VER'
  patch -sNp1 -i /src/ffmpeg-'$VER'.patch && patch -sNp1 -i /src/tls.patch
  source /opt/devkitpro/switchvars.sh
  F="-D__SWITCH__ -D_GNU_SOURCE -O2 -march=armv8-a -mtune=cortex-a57 -mtp=soft -fPIC -ftls-model=local-exec"
  ./configure --prefix=/out --disable-shared --enable-static \
    --cross-prefix=aarch64-none-elf- --enable-cross-compile \
    --arch=aarch64 --cpu=cortex-a57 --target-os=horizon --enable-pic \
    --extra-cflags="$F" --extra-cxxflags="$F" \
    --extra-ldflags="-fPIE -L${PORTLIBS_PREFIX}/lib -L${DEVKITPRO}/libnx/lib" \
    --disable-runtime-cpudetect --disable-programs --disable-debug --disable-doc --disable-autodetect \
    --enable-asm --enable-neon --disable-network --disable-avdevice --disable-avfilter \
    --disable-swscale --disable-swresample --disable-everything \
    --enable-decoder=mpeg1video,mpeg2video,ipu --enable-parser=mpegvideo,ipu \
    --enable-demuxer=mpegvideo,mpegps,ipu --enable-protocol=file \
    > /tmp/configure.txt 2>&1 || { tail -30 /tmp/configure.txt ffbuild/config.log; exit 1; }
  grep -i "^License" /tmp/configure.txt
  make -j6 install > /tmp/make.txt 2>&1 || { tail -30 /tmp/make.txt; exit 1; }
  rm -rf /out/share && cp COPYING.LGPLv2.1 /out/
'
if strings -a "$OUT/lib/libavcodec.a" | grep -q 'libavcodec license: LGPL'; then
  echo "PASS: LGPL FFmpeg in $OUT"
else
  echo "FAIL: not an LGPL build" >&2
  exit 1
fi
