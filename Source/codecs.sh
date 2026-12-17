#!/bin/bash
# Build only audio codecs and container parsers. All I/O stays in SnowAir.
set -eu
root="$PWD"
arch=$1
sdk=${2:-}
src="$root/ffmpeg-8.1.4"
if [ ! -d "$src" ]; then tar xf ffmpeg.tar.xz; fi
mkdir -p "codecs-$arch"
cd "codecs-$arch"
args=()
if [ "$arch" != linux ]; then
  args+=(--enable-cross-compile --target-os=darwin --arch="$arch")
  if [ "$(uname)" = Darwin ]; then
    args+=(--cc="clang -arch $arch" --ar=ar --nm=nm --ranlib=ranlib)
  else
    target=15.0
    ld=$(command -v ld64.lld-19 || true)
    if [[ "$sdk" == *10.6* ]]; then
      target=10.6
      args+=(--extra-cflags=-Dstatic_assert=_Static_assert)
      ld="$root/ctbin/bin/ld"
      args+=(--extra-ldflags="-nostartfiles -Wl,-e,_main")
    else
      args+=(--extra-ldflags=-mlinker-version=609)
    fi
    zig="$root/zig/ziglang/zig"
    args+=(--cc="$zig clang -target $arch-apple-macos$target -isysroot $sdk -isystem $root/zig/ziglang/lib/include -fuse-ld=$ld -Wno-unused-command-line-argument" --ar="$zig ar" --ranlib="$zig ranlib" --nm=false)
  fi
fi
"$src/configure" "${args[@]}" --disable-autodetect --disable-everything --disable-programs --disable-doc --disable-debug --disable-network --disable-asm --disable-avdevice --disable-avfilter --disable-swscale --disable-pthreads --disable-iconv --disable-bzlib --disable-zlib --disable-lzma --disable-symver --disable-runtime-cpudetect --enable-small --extra-cflags="-O1" \
  --enable-demuxer=aac,mp3,mov,flac,ogg,asf,wav \
  --enable-parser=aac,mpegaudio,flac,vorbis,opus \
  --enable-decoder=mp3float,mp2float,aac,flac,alac,vorbis,opus,wmav1,wmav2,pcm_s16le,pcm_s24le,pcm_s32le,pcm_f32le
make -j"${JOBS:-3}" libavformat/libavformat.a libavcodec/libavcodec.a libswresample/libswresample.a libavutil/libavutil.a
