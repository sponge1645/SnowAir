#!/bin/bash
# Run from a clean Source tree on macOS with Xcode command line tools.
set -euo pipefail
export MACOSX_DEPLOYMENT_TARGET=15.0
. ./modern-prepare
. ./modern-compile
cc() { xcrun clang -arch "$arch" -Wno-deprecated-declarations -O2 -std=gnu99 -c "$@"; }
plutil -replace CFBundleIdentifier -string io.github.sponge1645.SnowAir "$plist"
plutil -replace LSMinimumSystemVersion -string 15.0 "$plist"
plutil -replace CFBundleName -string "SnowAir Sequoia" "$plist"
plutil -insert CFBundleDisplayName -string "SnowAir Sequoia" "$plist"
for arch in arm64 x86_64; do
  bash codecs.sh "$arch"
  compile_objects
  xcrun clang -arch "$arch" -Wl,-dead_strip *.o codecs-$arch/{libavformat/libavformat,libavcodec/libavcodec,libswresample/libswresample,libavutil/libavutil}.a -framework Cocoa -framework SystemConfiguration -framework Network -framework ServiceManagement -lcurl -lexpat -framework AudioToolbox -framework AudioUnit -framework CoreAudio -o "app-$arch"
  mkdir "obj-$arch"
  mv *.o "obj-$arch/"
done
lipo -create app-arm64 app-x86_64 -output "$bin"
codesign --force --sign "${SNOW_SIGN_IDENTITY:--}" --timestamp=none "$app"
codesign --verify --strict --verbose=2 "$app"
lipo "$bin" -verify_arch x86_64 arm64
dwarfdump --uuid "$bin"
"$bin" --snow-receiver -V
