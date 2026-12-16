#!/bin/bash
# Run from a clean Source tree on macOS with Xcode command line tools.
set -euo pipefail
export MACOSX_DEPLOYMENT_TARGET=15.0
. ./modern-prepare
. ./modern-compile
cc() { xcrun clang -arch arm64 -arch x86_64 -Wno-deprecated-declarations -O2 -std=gnu99 -c "$@"; }
compile_objects
plutil -replace CFBundleIdentifier -string io.github.sponge1645.SnowAir "$plist"
plutil -replace LSMinimumSystemVersion -string 15.0 "$plist"
plutil -replace CFBundleName -string "SnowAir Sequoia" "$plist"
plutil -insert CFBundleDisplayName -string "SnowAir Sequoia" "$plist"
xcrun clang -arch arm64 -arch x86_64 -Wl,-dead_strip *.o -framework Cocoa -framework SystemConfiguration -framework Network -lcurl -lexpat -framework AudioToolbox -framework AudioUnit -framework CoreAudio -o "$bin"
codesign --force --sign "${SNOW_SIGN_IDENTITY:--}" --timestamp=none "$app"
codesign --verify --strict --verbose=2 "$app"
lipo "$bin" -verify_arch x86_64 arm64
dwarfdump --uuid "$bin"
"$bin" --snow-receiver -V
