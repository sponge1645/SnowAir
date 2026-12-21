# SnowAir

Experimental **Передатчик…** sends a selected Core Audio input to one private IPv4 destination via VBAN Stream1, classic unencrypted RAOP L16 or UPnP AVTransport with live HTTP L16. System audio requires a separate loopback driver. Use a trusted LAN. See README.ru.txt.

SnowAir receives audio over **AirPlay 1** and **UPnP AV / DLNA**. Both start by default. For example, a Mac named Studio advertises `Studio · AirPlay` and `Studio · UPnP / DLNA`. The menu shows each channel's status. Check individual protocols in **Каналы**. At least one stays selected. The choice persists across launches. Switching interrupts playback and restarts a running receiver. Refresh the device list if the sender cached the previous service. The selected output and master volume apply to both channels. AirPlay takes priority and stops UPnP playback. Disconnect AirPlay before starting a new UPnP stream.

On Windows, try [Stream To Speaker](https://github.com/Mihonarium/StreamToSpeaker) on the same IPv4 subnet. Choose the UPnP entry to stream system audio. Allow local connections on both computers. SSDP uses UDP 1900 and the receiver picks an available HTTP port. The port, delay and IPv4-only settings in SnowAir apply to AirPlay.

### Windows system audio

Enable VBAN or Scream alongside AirPlay and DLNA. CoreAudio mixes overlapping UDP and TV audio. The monitor follows one active source at a time. Use a trusted local IPv4 subnet. Incoming audio is unauthenticated.

* **Scream** — install the [Windows driver](https://github.com/duncanthrax/scream/releases) and select Scream as stereo playback device. Default multicast 239.255.77.77 on UDP 4010, or unicast to this Mac.
* **VBAN** — in [VoiceMeeter Banana](https://vb-audio.com/Voicemeeter/banana.htm), route Windows playback to B1, enable VBAN and an outgoing B1 stereo stream to the Mac's IPv4 address on UDP 6980. Choose PCM 16 bit at 48 kHz.

First active sender and stream wins until 300 ms idle. Integer PCM mono/stereo 16/24/32 bit input, 16-bit stereo output. Start with 150 ms buffering. No clock drift correction for these UDP inputs.

### DLNA audio

For music files, try Windows **Cast to Device** or select SnowAir as the renderer in BubbleUPnP. Pick the music on the controller, including from a NAS. SnowAir fetches the selected HTTP URL directly. The controller and media server must share a local IPv4 subnet with the Mac. URLs must use numeric IPv4 addresses. No proxies, redirects, login, HTTPS or internet streams. Use a trusted LAN. There is no password.

* MP3, AAC (ADTS and M4A), ALAC, FLAC, Ogg Vorbis/Opus, WMA 1/2, PCM WAV, live stereo 16-bit WAV and L16 at 44.1/48 kHz. FFmpeg 8.1.4 audio libraries are built in.
* Play, stop, pause, resume, volume, mute, track metadata, position, queue one next URI, GENA notifications and time seeking in files. Previous restarts the current track. Seeking depends on the container and server. HTTP byte ranges are recommended, especially for M4A. A live source may disconnect during a long pause.
* This alpha implements the audio renderer role. No DLNA certification, library browsing on the Mac, DRM, video, Sonos grouping or exhaustive device compatibility testing.

**macOS 15 or later** — use the Sequoia ZIP (arm64/x86_64). The app has separate preferences and asks for local network access. Its ad hoc signature is neither an Apple Developer ID nor notarization. Close other copies first. A UDP path diagnostic of `localNetworkDenied` indicates a system policy denial. A successful Terminal session does not establish Finder permissions. See [Apple TN3179](https://developer.apple.com/documentation/technotes/tn3179-understanding-local-network-privacy).

To build on a Mac, run `cd Source && bash modern.sh` in a fresh checkout with Xcode and the macOS 15 SDK or later. Optionally set SNOW_SIGN_IDENTITY to your own Apple-issued code-signing identity. The Linux release job uses ci-sequoia.sh and verifies ad hoc code hashes on both architectures.

## Legacy Intel build

An experimental audio receiver for Intel Macs running Mac OS X 10.6 Snow Leopard. Built with [Shairport Sync 5.8.2](https://github.com/mikebrady/shairport-sync/releases/tag/5.8.2), Bonjour and CoreAudio. Includes i386 and x86_64. The menu is in Russian.

[Download a test build](https://github.com/sponge1645/SnowAir/releases) · [Инструкция на русском](README.ru.txt)

## Try it

Download the SnowAir ZIP from release assets. Extract it, move SnowAir.app to Applications and open it. Allow incoming connections if prompted. On the same LAN, choose the name shown under the broadcast icon in the AirPlay audio picker. Start at low volume.

Enable **Запустить при старте системы** in the menu to open SnowAir at login for the current account. Move the app to Applications first. SnowAir reads the system login item status when the menu opens. A dash on Sequoia indicates approval is pending. Select the item again to open System Settings.

If TCP port 5000 is occupied, SnowAir tries ports 5001–5050 before advertising via Bonjour. Restart the receiver after renaming the computer.

Open **Настройки…** under the broadcast icon. Choose a CoreAudio device, then try **Тест звука** to play a local tone. **Применить** saves the settings and restarts the receiver. Reconnect the sender. An empty name follows the system name. Manual ports use 1024–65535 without fallback. Volume attenuates the sender. Delay offsets AirPlay timing by up to 500 ms either way within buffer limits. Profiles select AirPlay conversion quality and set a shared buffer target of 150, 350, 550 or 1500 ms. Adjust **Буфер** separately from 100 to 3000 ms in 50 ms steps.

For intermittent audio, try **Режим звука → Стабильный** (1500 ms), apply and reconnect. DLNA prefills a bounded PCM queue before playback and after starvation. AirPlay keeps up to 550 ms in the output queue and adds the remainder to the RTP timeline. This adds 950 ms of latency in the stable profile and can affect video sync.

Save ~/Library/Logs/SnowAir.log before restarting. AirPlay reports missing and late packets, resend requests and cumulative output underruns. DLNA reports queue underruns per stream. These counters help locate a stall but cannot identify its cause on their own.

**!** indicates an unexpected exit. Save `~/Library/Logs/SnowAir.log` before restarting. The app has no Dock icon.

The legacy build is unsigned. Playback on Snow Leopard remains unverified. Use only on a trusted LAN because anyone on it can stream audio without a password. No AirPlay 2 or screen mirroring.

## Build

On Linux with a C compiler and libcurl and Expat development headers, run `cd Source && bash codecs.sh linux && python3 test-air-buffer.py && python3 test-renderer.py`. The test uses loopback sockets and a PCM test sink. It does not exercise Bonjour, multicast on a real LAN or CoreAudio.

Run `bash ci.sh` from a clean checkout on x86_64 Ubuntu 22.04 with a C compiler, GNU Make, Python 3, pip, curl, Git, patch, tar, unzip and zip. The script downloads Zig, cctools, ld64, TAPI and a copy of the 10.6 SDK. Check the SDK licence before building. The SDK is not bundled. Each architecture is compiled separately and combined with lipo.

[Sources and licensing](Source/NOTICE.txt) · [Compatibility patch](Source/snow.patch)

For IPv6 timing errors, try **IPv4** in Settings and reconnect. This limits AirPlay to IPv4, leaves Bonjour discovery unchanged and requires IPv4 on both devices.

### Comparing Finder and Terminal with the legacy build

Finder starts the receiver as a separate process using the same SnowAir executable as the menu. The standalone SnowAir.receiver remains available for comparison. Check the first line of ~/Library/Logs/SnowAir.log for the integrated mode and IPv4 setting. Close the app before running either command. Stop each test with Ctrl+C.

```sh
SNOW_IPV4=1 /Applications/SnowAir.app/Contents/MacOS/SnowAir --snow-receiver -a "SnowAir Test" -p 4444 -vv
SNOW_IPV4=1 /Applications/SnowAir.app/Contents/MacOS/SnowAir.receiver -a "SnowAir Test" -p 4444 -vv
```

### Live monitor

Open Settings during playback. The panel shows producer-side stereo peak/RMS,
full-scale sample count, source, traffic, PCM queue, output starvation and
receiver CPU (100% per core) alongside total host load. Each graph scales
independently over about one minute. In dual mode the latest active source wins.
HTTP reads are chunks, not network packets. Scream has no sequence numbers.
VBAN sequence gaps can include reordering. AirPlay reports session counters
and the local PCM queue excluding the RTP reserve. Idle gaps include pauses.
A full-scale sample alone does not establish clipping or DAC behaviour.

### Low latency for VBAN and Scream
Enable **Минимальная задержка VBAN и Scream** in Settings and apply.
This overrides the shared buffer for UDP only. The 24 ms prefill excludes
sender and device latency. On overload the receiver skips packets older than
40 ms where socket timestamps exist, and trims six oldest blocks when the
12-block FIFO fills. Disable the option if audible skips occur.

### Network adapters
The four menus at the top of Settings select AirPlay, UPnP / DLNA, VBAN and
Scream interfaces independently. Automatic retains the original behavior.
Manual selections use IPv4 and persist by BSD name. Apply again after a DHCP
change or reconnect. For direct Ethernet use a different subnet from Wi-Fi
and send VBAN to the Mac's Ethernet address, port 6980.

### Live artifact hints
The monitor compares input PCM with software output before CoreAudio for
all four transports. It flags sustained near-full-scale runs and isolated
impulses for five seconds. Check SnowAir diagnostic lines in SnowAir.log
for timestamps and cumulative totals. These are heuristics. No audio is
recorded and hardware output cannot be assessed from software samples alone.
