#!/bin/bash
set -eu
cd Source
python3 -m pip install --target zig ziglang==0.13.0
mkdir ctbin
while read -r hash name; do
  curl -fsSL --retry 3 "https://conda.anaconda.org/conda-forge/linux-64/$name" -o "$name"
  echo "$hash  $name" | sha256sum -c -
  tar xjf "$name" -C ctbin
done < ../tools.sha256
curl -fsSL --retry 3 https://github.com/phracker/MacOSX-SDKs/releases/download/11.3/MacOSX10.6.sdk.tar.xz -o sdk.xz
echo 'ad93f3e25c1ee71e457ced1a9c106c2e6741afb96252f259a5b7c625d1156fe8  sdk.xz' | sha256sum -c -
tar xf sdk.xz
bash build.sh
for f in SnowAir.app/Contents/MacOS/*; do ctbin/bin/lipo "$f" -verify_arch i386 x86_64; done
mv SnowAir.app ..
cd ..
git archive --format=zip -o SnowAir.zip HEAD Source README.ru.txt README.md
zip -qr SnowAir.zip SnowAir.app
unzip -tq SnowAir.zip
