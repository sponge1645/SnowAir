#!/bin/bash
# Run in a clean copy of Source on Linux with ziglang 0.13.0 in zig/,
# MacOSX10.6.sdk and cctools 949.0.1 / ld64 530 in ctbin/bin.
set -e
for f in *.tgz; do tar xzf "$f"; done
patch shairport-sync-5.8.2/shairport.c < snow.patch
patch shairport-sync-5.8.2/rtsp.c < ports.patch
(cd shairport-sync-5.8.2 && patch -p0 < ../interfaces.patch)
patch shairport-sync-5.8.2/rtp.c < network.patch
patch shairport-sync-5.8.2/audio_coreaudio.c < audio.patch
patch shairport-sync-5.8.2/audio_coreaudio.c < dual.patch
patch shairport-sync-5.8.2/audio_coreaudio.c < air-buffer.patch
patch shairport-sync-5.8.2/player.c < air-player.patch
patch shairport-sync-5.8.2/audio_coreaudio.c < meter-audio.patch
patch shairport-sync-5.8.2/player.c < meter-player.patch
export ARCH=x86_64
bash codecs.sh "$ARCH" "$PWD/MacOSX10.6.sdk"
bash compile
bash link
bash integrated
mkdir obj64
mv *.o obj64/
export ARCH=i386
bash codecs.sh "$ARCH" "$PWD/MacOSX10.6.sdk"
bash compile
bash link
bash integrated
bash gui
cp Info.plist SnowAir.app/Contents/
chmod 755 SnowAir.app/Contents/MacOS/*

mkdir -p SnowAir.app/Contents/Resources
cp SnowAir.icns SnowAir.app/Contents/Resources/
