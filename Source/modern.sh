#!/bin/bash
# Run from a clean Source tree on macOS with Xcode command line tools.
set -euo pipefail
export MACOSX_DEPLOYMENT_TARGET=15.0
S=shairport-sync-5.8.2
P=popt-1.19/src
L=libconfig-1.7.3/lib
M=mbedtls-2.28.9
for f in *.tgz; do tar xzf "$f"; done
patch "$S/shairport.c" < snow.patch
patch "$S/rtsp.c" < ports.patch
patch "$S/rtp.c" < network.patch
patch "$S/audio_coreaudio.c" < audio.patch
patch "$S/rtp.c" < route.patch
# Use system time, CoreAudio constants and the standard macOS runtime.
grep -E '^#define (CONFIG_|PACKAGE_VERSION|SYSCONFDIR)|^#include' flags.h > "$S/config.h"
cc() { xcrun clang -arch arm64 -arch x86_64 -Wno-deprecated-declarations -O2 -std=gnu99 -c "$@"; }
cc -I$S -I$P -I$L -I$M/include -Dmain=snow_receiver_main -include $S/config.h -include $S/utilities/debug.h \
  $S/{shairport,common,rtp,player,audio,loudness,activity_monitor,rtsp,alac,audio_coreaudio}.c \
  $S/mdns/{mdns,mdns_record,mdns_record_set,mdns_registry,mdns_services,mdns_dns_sd}.c \
  $S/utilities/{debug,network_utilities,rtsp_message_utilities,string_utilities,general_utilities,exit}.c
mv debug.o receiver_debug.o
cc -I$P -DPOPT_SYSCONFDIR='"/etc"' -DHAVE_STPCPY -DHAVE_STRERROR -DHAVE_VASPRINTF -DHAVE_GLOB_H -DHAVE_FNMATCH_H -DPACKAGE='"popt"' $P/popt*.c
cc -I$L $L/*.c
cc -I$M/include $M/library/*.c
cc -fblocks -DSNOW_MODERN=1 SnowAir.m Route.m
app=SnowAir.app
mkdir -p "$app/Contents/"{MacOS,Resources}
cp SnowAir.icns "$app/Contents/Resources/"
plist="$app/Contents/Info.plist"
cp Info.plist "$plist"
plutil -replace CFBundleIdentifier -string io.github.sponge1645.SnowAir "$plist"
plutil -replace LSMinimumSystemVersion -string 15.0 "$plist"
plutil -replace CFBundleName -string "SnowAir Sequoia" "$plist"
plutil -insert CFBundleDisplayName -string "SnowAir Sequoia" "$plist"
bin="$app/Contents/MacOS/SnowAir"
xcrun clang -arch arm64 -arch x86_64 -Wl,-dead_strip *.o -framework Cocoa -framework SystemConfiguration -framework Network -framework AudioToolbox -framework AudioUnit -framework CoreAudio -o "$bin"
codesign --force --sign "${SNOW_SIGN_IDENTITY:--}" --timestamp=none "$app"
codesign --verify --strict --verbose=2 "$app"
lipo "$bin" -verify_arch x86_64 arm64
dwarfdump --uuid "$bin"
"$bin" --snow-receiver -V
