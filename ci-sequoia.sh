#!/bin/bash
set -euo pipefail
cd Source
fetch(){
  curl --fail -sSL --retry 3 "$1" -o "$2"
  echo "$3  $2" | sha256sum -c -
}
fetch https://github.com/joseluisq/macosx-sdks/releases/download/15.2/MacOSX15.2.sdk.tar.xz sdk.xz b090a2bd6b0566616da8bdb9a88ab84e842fd3f44ff4be6a3d795a599d462a0e
tar xf sdk.xz
fetch https://github.com/indygreg/apple-platform-rs/releases/download/apple-codesign/0.29.0/apple-codesign-0.29.0-x86_64-unknown-linux-musl.tar.gz sign.tar.gz dbe85cedd8ee4217b64e9a0e4c2aef92ab8bcaaa41f20bde99781ff02e600002
tar xzf sign.tar.gz --strip-components=1
python3 -m pip install --target zig ziglang==0.13.0
. ./modern-prepare
. ./modern-compile
sdk="$PWD/MacOSX15.2.sdk"
cc(){
  zig/ziglang/zig clang -target "$arch-apple-macos15.0" -isysroot "$sdk" -isystem "$PWD/zig/ziglang/lib/include" -std=gnu99 -Wno-deprecated-declarations -c -O1 "$@"
}
for arch in arm64 x86_64; do
  bash codecs.sh "$arch" "$sdk"
  compile_objects
  ld64.lld-19 -arch "$arch" -platform_version macos 15.0 15.2 -syslibroot "$sdk" -dead_strip *.o codecs-$arch/{libavformat/libavformat,libavcodec/libavcodec,libswresample/libswresample,libavutil/libavutil}.a -lSystem -lobjc -framework Foundation -framework AppKit -framework Cocoa -framework SystemConfiguration -framework Network -framework ServiceManagement -lcurl -lexpat -framework AudioToolbox -framework AudioUnit -framework CoreAudio -framework CoreFoundation -o "app-$arch"
  mkdir "obj-$arch"
  mv *.o "obj-$arch/"
done
llvm-lipo-19 -create app-arm64 app-x86_64 -output "$bin"
python3 - <<'PY'
import plistlib, pathlib
p=pathlib.Path('SnowAir.app/Contents/Info.plist')
d=plistlib.loads(p.read_bytes())
d.update(CFBundleIdentifier='io.github.sponge1645.SnowAir',LSMinimumSystemVersion='15.0',CFBundleName='SnowAir Sequoia', CFBundleDisplayName='SnowAir Sequoia')
p.write_bytes(plistlib.dumps(d))
PY
./rcodesign sign "$app"
python3 verify-adhoc.py
chmod 755 "$bin"
cd ..
git archive --format=zip -o Sequoia.zip HEAD Source README.ru.txt README.md
(cd Source; zip -qr ../Sequoia.zip SnowAir.app)
unzip -tq Sequoia.zip
