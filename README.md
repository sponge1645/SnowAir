# SnowAir

**macOS 15 or later** — use the Sequoia ZIP (arm64/x86_64). The app has separate preferences and asks for local network access. Its ad hoc signature is neither an Apple Developer ID nor notarization. Close other copies first. A UDP path diagnostic of `localNetworkDenied` indicates a system policy denial. A successful Terminal session does not establish Finder permissions. See [Apple TN3179](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy).

To build on a Mac, run `cd Source && bash modern.sh` in a fresh checkout with Xcode and the macOS 15 SDK or later. Optionally set SNOW_SIGN_IDENTITY to your own Apple-issued code-signing identity. The Linux release job uses ci-sequoia.sh and verifies ad hoc code hashes on both architectures.

## Legacy Intel build

An experimental AirPlay 1 audio receiver for Intel Macs running Mac OS X 10.6 Snow Leopard. Built with [Shairport Sync 5.8.2](https://github.com/mikebrady/shairport-sync/releases/tag/5.8.2), Bonjour and CoreAudio. Includes i386 and x86_64. The menu is in Russian.

[Download a test build](https://github.com/sponge1645/SnowAir/releases) · [Инструкция на русском](README.ru.txt)

## Try it

Download the SnowAir ZIP from release assets. Extract it, move SnowAir.app to Applications and open it. Allow incoming connections if prompted. On the same LAN, choose the name shown under the broadcast icon in the AirPlay audio picker. Start at low volume.

If TCP port 5000 is occupied, SnowAir tries ports 5001–5050 before advertising via Bonjour. Restart the receiver after renaming the computer.

Open **Настройки…** under the broadcast icon. Choose a CoreAudio device, then try **Тест звука** to play a local tone. **Применить** saves the settings and restarts the receiver. Reconnect the sender. An empty name follows the system name. Manual ports use 1024–65535 without fallback. Volume attenuates the sender. Delay offsets AirPlay timing by up to 500 ms either way within buffer limits. Profiles request different conversion quality and target 150/350/550 ms buffers without changing pitch or tempo.

**!** indicates an unexpected exit. Save `~/Library/Logs/SnowAir.log` before restarting. The app has no Dock icon.

This unsigned alpha has not been playback-tested on Snow Leopard. Use only on a trusted LAN because anyone on it can stream audio without a password. No AirPlay 2 or screen mirroring.

## Build

Run `bash ci.sh` from a clean checkout on x86_64 Ubuntu 22.04 with Python 3, pip, curl, Git, patch, tar, unzip and zip. The script downloads Zig, cctools, ld64, TAPI and a copy of the 10.6 SDK. Check the SDK licence before building. The SDK is not bundled. Each architecture is compiled separately and combined with lipo.

[Sources and licensing](Source/NOTICE.txt) · [Compatibility patch](Source/snow.patch)

For IPv6 timing errors, try **Только IPv4** in Settings and reconnect. This limits the receiver to IPv4, leaves Bonjour discovery unchanged and requires IPv4 on both devices.

### Comparing Finder and Terminal with the legacy build

Finder starts the receiver as a separate process using the same SnowAir executable as the menu. The standalone SnowAir.receiver remains available for comparison. Check the first line of ~/Library/Logs/SnowAir.log for the integrated mode and IPv4 setting. Close the app before running either command. Stop each test with Ctrl+C.

```sh
SNOW_IPV4=1 /Applications/SnowAir.app/Contents/MacOS/SnowAir --snow-receiver -a "SnowAir Test" -p 4444 -vv
SNOW_IPV4=1 /Applications/SnowAir.app/Contents/MacOS/SnowAir.receiver -a "SnowAir Test" -p 4444 -vv
```
