# SnowAir

An experimental AirPlay 1 audio receiver for Intel Macs running Mac OS X 10.6 Snow Leopard. Built with [Shairport Sync 5.8.2](https://github.com/mikebrady/shairport-sync/releases/tag/5.8.2), Bonjour and CoreAudio. Includes i386 and x86_64. The menu is in Russian.

[Download a test build](https://github.com/sponge1645/SnowAir/releases) · [Инструкция на русском](README.ru.txt)

## Try it

Download the SnowAir ZIP from release assets. Extract it, move SnowAir.app to Applications and open it. Allow incoming connections if prompted. On the same LAN, choose the computer name shown in the Air menu in the AirPlay audio picker. Start at low volume.

If TCP port 5000 is occupied, SnowAir tries ports 5001–5050 before advertising via Bonjour. Restart the receiver after renaming the computer.

The Air menu controls the receiver. **Air ●** indicates a running process. **Air !** indicates an unexpected exit. Save `~/Library/Logs/SnowAir.log` before restarting. The app has no Dock icon.

This unsigned alpha has not been playback-tested on Snow Leopard. Use only on a trusted LAN because anyone on it can stream audio without a password. No AirPlay 2 or screen mirroring.

## Build

Run `bash ci.sh` from a clean checkout on x86_64 Ubuntu 22.04 with Python 3, pip, curl, Git, patch, tar, unzip and zip. The script downloads Zig, cctools, ld64, TAPI and a copy of the 10.6 SDK. Check the SDK licence before building. The SDK is not bundled. Each architecture is compiled separately and combined with lipo.

[Sources and licensing](Source/NOTICE.txt) · [Compatibility patch](Source/snow.patch)
