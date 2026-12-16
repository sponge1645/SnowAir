# SnowAir

SnowAir receives audio over **AirPlay 1** and **UPnP AV**. Both start automatically. For example, a Mac named Studio advertises `Studio · AirPlay` and `Studio · UPnP`. The menu shows each channel's status. Sender apps may group both entries. The selected output and master volume apply to both channels. AirPlay takes priority and stops UPnP playback. Disconnect AirPlay before starting a new UPnP stream.

On Windows, try [Stream To Speaker](https://github.com/Mihonarium/StreamToSpeaker) on the same IPv4 subnet. Choose the UPnP entry to stream system audio. Allow local connections on both computers. SSDP uses UDP 1900 and the receiver picks an available HTTP port. The port, delay, conversion profile and IPv4-only settings in SnowAir apply to AirPlay.

UPnP support targets live HTTP audio served directly by the controller at its own numeric IPv4 address. It accepts 16-bit stereo PCM in WAV at 44.1 or 48 kHz and big-endian L16 at 44.1 kHz. Third-party media URLs, compressed codecs, seeking, GENA subscriptions and Sonos grouping are outside this alpha. Use a trusted LAN. There is no password.

**macOS 15 or later** — use the Sequoia ZIP (arm64/x86_64). The app has separate preferences and asks for local network access. Its ad hoc signature is neither an Apple Developer ID nor notarization. Close other copies first. A UDP path diagnostic of `localNetworkDenied` indicates a system policy denial. A successful Terminal session does not establish Finder permissions. See [Apple TN3179](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy).

To build on a Mac, run `cd Source && bash modern.sh` in a fresh checkout with Xcode and the macOS 15 SDK or later. Optionally set SNOW_SIGN_IDENTITY to your own Apple-issued code-signing identity. The Linux release job uses ci-sequoia.sh and verifies ad hoc code hashes on both architectures.

## Legacy Intel build

An experimental audio receiver for Intel Macs running Mac OS X 10.6 Snow Leopard. Built with [Shairport Sync 5.8.2](https://github.com/mikebrady/shairport-sync/releases/tag/5.8.2), Bonjour and CoreAudio. Includes i386 and x86_64. The menu is in Russian.

[Download a test build](https://github.com/sponge1645/SnowAir/releases) · [Инструкция на русском](README.ru.txt)

## Try it

Download the SnowAir ZIP from release assets. Extract it, move SnowAir.app to Applications and open it. Allow incoming connections if prompted. On the same LAN, choose the name shown under the broadcast icon in the AirPlay audio picker. Start at low volume.

If TCP port 5000 is occupied, SnowAir tries ports 5001–5050 before advertising via Bonjour. Restart the receiver after renaming the computer.

Open **Настройки…** under the broadcast icon. Choose a CoreAudio device, then try **Тест звука** to play a local tone. **Применить** saves the settings and restarts the receiver. Reconnect the sender. An empty name follows the system name. Manual ports use 1024–65535 without fallback. Volume attenuates the sender. Delay offsets AirPlay timing by up to 500 ms either way within buffer limits. Profiles request different conversion quality and target 150/350/550 ms buffers without changing pitch or tempo.

**!** indicates an unexpected exit. Save `~/Library/Logs/SnowAir.log` before restarting. The app has no Dock icon.

The legacy build is unsigned. Playback on Snow Leopard remains unverified. Use only on a trusted LAN because anyone on it can stream audio without a password. No AirPlay 2 or screen mirroring.

## Build

On Linux with a C compiler and libcurl and Expat development headers, run `cd Source && python3 test-renderer.py`. The test uses loopback sockets and a PCM test sink. It does not exercise Bonjour, multicast on a real LAN or CoreAudio.

Run `bash ci.sh` from a clean checkout on x86_64 Ubuntu 22.04 with Python 3, pip, curl, Git, patch, tar, unzip and zip. The script downloads Zig, cctools, ld64, TAPI and a copy of the 10.6 SDK. Check the SDK licence before building. The SDK is not bundled. Each architecture is compiled separately and combined with lipo.

[Sources and licensing](Source/NOTICE.txt) · [Compatibility patch](Source/snow.patch)

For IPv6 timing errors, try **Только IPv4** in Settings and reconnect. This limits AirPlay to IPv4, leaves Bonjour discovery unchanged and requires IPv4 on both devices.

### Comparing Finder and Terminal with the legacy build

Finder starts the receiver as a separate process using the same SnowAir executable as the menu. The standalone SnowAir.receiver remains available for comparison. Check the first line of ~/Library/Logs/SnowAir.log for the integrated mode and IPv4 setting. Close the app before running either command. Stop each test with Ctrl+C.

```sh
SNOW_IPV4=1 /Applications/SnowAir.app/Contents/MacOS/SnowAir --snow-receiver -a "SnowAir Test" -p 4444 -vv
SNOW_IPV4=1 /Applications/SnowAir.app/Contents/MacOS/SnowAir.receiver -a "SnowAir Test" -p 4444 -vv
```
