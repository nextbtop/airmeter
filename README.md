# AirMeter

> A modern, native C++20 and Qt6 passive 802.11 Wi-Fi throughput meter for Linux.

![AirMeter Screenshot with Devices and Diagnostics Panel](docs/screenshots/airmeter-diagnostics.png)

## About

**AirMeter** is a native C++20 and pure Qt6 desktop and CLI utility for Linux that passively estimates live **Download** and **Upload** Wi-Fi throughput for a nearby router using **802.11 and Radiotap frame headers and lengths only**.

Built from scratch in the clean modern desktop style of **[LinSSID-NG](https://github.com/nextbtop/linssid-ng)**, AirMeter uses a 100% native `libnl3` + `libpcap` capture engine with **zero Wireshark / `tshark` dependency**, **zero Python runtime**, and **zero payload inspection or decryption**.

- **Version:** `1.0.4`
- **License:** `GPL-3.0-or-later`
- **Repository:** https://github.com/nextbtop/airmeter

> **Scope & Ethics Notice:** AirMeter is an experimental passive Wi-Fi diagnostics tool designed for networks you own or are explicitly authorized to monitor. It reads only unencrypted 802.11 MAC and Radiotap headers (payloads are sliced off before leaving the helper, EAPOL `0x888E` handshake frames are explicitly discarded, and traffic is never decrypted). Because it observes wireless frames over the air, measurements reflect active Wi-Fi traffic on the selected channel rather than ISP link capacity directly.

## Highlights

- **100% native C++20 capture engine (`libnl3` + `libpcap`):** No `tshark`, no Wireshark, no shell scripts. A tiny privilege-separated helper (`airmeter-capture-helper`, zero Qt) handles temporary monitor mode via Polkit while the Qt6 GUI never runs as root.
- **Safe monitor mode & guaranteed Wi-Fi restore:** Creates a dedicated virtual monitor interface (`airmon0`) for cards like Intel `iwlwifi` (with automatic in-place fallback for USB drivers that disallow virtual monitor interfaces). A `poll()` stdin-EOF watchdog, RAII `MonitorGuard`, and NetworkManager D-Bus restore ensure your Wi-Fi returns cleanly to managed mode on Stop, timeout, window close, or crash — plus a one-click **Restore Wi-Fi** button and `--restore` CLI command.
- **Unprivileged router discovery:** Scans nearby `2.4 / 5 / 6 GHz` routers via `nl80211` and NetworkManager / `iwd` D-Bus, decoding **Wi-Fi 4 / 5 / 6 / 6E / 7**, channel width (`20 / 40 / 80 / 160 / 320 MHz`), **BSS Load**, **IEEE OUI vendor** (~40.6k embedded entries), and **Router Model / Name** (WPS & Cisco CCX1 IEs).
- **Adapter hardware & compatibility strip:** Automatically detects your Wi-Fi card's PCIe/USB hardware model, Linux kernel driver, supported bands, and real Linux monitor-mode support, and flags driver/band quirks (such as Intel `iwlwifi` 5/6 GHz beamforming) before you start capturing.
- **Custom HiDPI `QPainter` live chart:** Smooth 1-second Download & Upload curves with **Best-5s** reference overlays, optional **Raw Air** and **BSS Load %** traces, interactive hover crosshair with per-second PHY/RSSI tooltips, and **System / Light / Dark** themes.
- **Zero manual MAC entry & reliability checks:** Automatically tracks the busiest client device (including randomized MACs) or switches seamlessly to **All devices** or any observed client. Uses per-TID modulo-4096 sequence-gap accounting, bad-FCS filtering, and reverse-ACK hidden-traffic detection to report capture reliability clearly.
- **Export, offline replay & headless CLI:** Atomic human-readable `.txt` reports (default), `.csv`, and `.json` exports (with optional OUI-preserving MAC anonymization), offline `.pcap` / `.json` replay, and full `--cli` operation.

## Wi-Fi Adapter & Driver Compatibility

AirMeter uses standard Linux `nl80211` / `mac80211` drivers — no vendor-specific SDKs are needed, though Linux Wi-Fi chipsets differ in how well their firmware captures other devices' high-rate frames in monitor mode:

| Adapter / Driver | Monitor Mode | 2.4 GHz (Wi-Fi 4) | 5 / 6 GHz (Wi-Fi 5 / 6 / 6E) | Notes |
|---|---|---|---|---|
| **MediaTek** (`mt76` / `mt7921u` / `mt7612u`) | Virtual / In-place | Excellent | Excellent | Best external USB option for full 5/6 GHz VHT/HE capture |
| **Intel AX200 / AX210 / AX211** (`iwlwifi`) | Virtual `airmon0` | Very good | Partial (AP-dependent) | `iwlmvm` firmware can drop beamformed 5/6 GHz VHT/HE downlink frames; AirMeter warns automatically |
| **Atheros / Qualcomm** (`ath9k` / `ath10k` / `ath11k`) | Virtual / In-place | Very good | Good | Solid open-source Linux monitor support |
| **Realtek** (`rtw88` / `rtw89` / `rtl88xxau`) | Varies by driver | Good–Fair | Varies | Out-of-tree drivers vary; in-place fallback handles drivers without virtual VIFs |

## Installation

### Portable AppImage (Linux x86_64)

Download `AirMeter-1.0.4-x86_64.AppImage` from [GitHub Releases](https://github.com/nextbtop/airmeter/releases), make it executable, and run it:

```bash
chmod +x AirMeter-1.0.4-x86_64.AppImage
./AirMeter-1.0.4-x86_64.AppImage
```

*(Full live capture works out of the box from the AppImage: when you click **START**, AirMeter automatically stages its standalone `airmeter-capture-helper` and its bundled `libnl`/`libpcap` libraries into a private `0700` temporary directory so `pkexec` can authorize temporary monitor mode across any Linux distribution, then cleans it up on exit.)*

### Ubuntu / Linux Mint / Debian (`.deb`)

Download the single universal `airmeter_1.0.4_amd64.deb` package from [GitHub Releases](https://github.com/nextbtop/airmeter/releases). It is built on Debian 12 (Bookworm) for broad forward compatibility across modern 64-bit (`amd64`) distributions with Qt 6.4+:

- **Ubuntu 24.04 LTS, Ubuntu 26.04 LTS**, and derivatives (**Linux Mint 22.x / 23.x**, Pop!_OS 24.04+, Zorin OS, etc.)
- **Debian 12 (Bookworm), Debian 13 (Trixie)**, and derivatives (LMDE 6/7, MX Linux 23+, etc.)

Double-click the downloaded `.deb` to open it in your Software Manager (GDebi, Discover, or GNOME Software), or install it from a terminal:

```bash
sudo apt install ./airmeter_1.0.4_amd64.deb
```

Required Qt6, `libnl`, `libpcap`, and `pkexec` runtime packages are installed automatically, along with the desktop menu icon and Polkit capture helper policy.

> **Older releases:** Distributions such as **Ubuntu 22.04 LTS**, **Linux Mint 21.x**, or **Debian 11** ship Qt 6.2 or no Qt6 and cannot install this `.deb` — please use the [Portable AppImage](#portable-appimage-linux-x86_64) instead.

### Arch Linux / CachyOS

#### Pre-built native package (recommended — zero compiling)

Download `airmeter-1.0.4-1-x86_64.pkg.tar.zst` from [GitHub Releases](https://github.com/nextbtop/airmeter/releases) and install it with `pacman`:

```bash
sudo pacman -U airmeter-1.0.4-1-x86_64.pkg.tar.zst
```

This installs `/usr/bin/airmeter`, `/usr/lib/airmeter/airmeter-capture-helper`, the Polkit policy, desktop entry, AppStream metadata, and vector icon.

#### Build from source (`PKGBUILD`)

```bash
cd packaging/arch
makepkg -si
```

### Build from Source

#### Dependencies

- **Arch Linux / CachyOS:**
  ```bash
  sudo pacman -S --needed base-devel cmake ninja pkgconf qt6-base qt6-svg libnl libpcap
  ```
- **Ubuntu 24.04+:**
  ```bash
  sudo apt-get update && sudo apt-get install -y \
    build-essential cmake ninja-build pkg-config \
    qt6-base-dev qt6-base-dev-tools libqt6svg6-dev \
    libnl-3-dev libnl-genl-3-dev libpcap-dev
  ```
- **Fedora:**
  ```bash
  sudo dnf install -y \
    gcc-c++ cmake ninja-build pkgconf-pkg-config \
    qt6-qtbase-devel qt6-qtsvg-devel libnl3-devel libpcap-devel
  ```

#### Build & Test

```bash
cmake --preset release
cmake --build --preset release
ctest --preset release --output-on-failure
```

For debug and sanitizer builds (`-Werror`):

```bash
cmake --preset debug -DAIRMETER_WARNINGS_AS_ERRORS=ON
cmake --build --preset debug
ctest --preset debug --output-on-failure

cmake --preset asan -DAIRMETER_WARNINGS_AS_ERRORS=ON
cmake --build --preset asan
ctest --preset asan --output-on-failure
```

## Usage & CLI Options

```bash
airmeter                                                              # Launch Qt6 GUI
airmeter --replay tests/fixtures/sample_dlinkap_session.json          # Preview sample session in GUI
airmeter --list-interfaces                                            # List adapters, models & monitor support
airmeter --scan-once --iface wlan0                                    # Dump nearby routers (unprivileged)
airmeter --cli --iface wlan0 --ssid MyRouter --channel 11 --width HT20 --duration 45 --out report.txt
airmeter --cli --replay capture.pcap --ssid MyRouter --out summary.txt --anonymize
airmeter --restore --iface wlan0                                      # Emergency restore to managed mode
airmeter --version                                                    # Print version
airmeter --help                                                       # Show full CLI help
```

### Keyboard Shortcuts

| Shortcut | Action |
|---|---|
| `F5` | Start / Stop passive capture |
| `Ctrl+R` | Scan nearby routers |
| `Ctrl+F` | Focus router filter |
| `Ctrl+I` | Toggle Devices & Diagnostics drawer |
| `Ctrl+O` | Open offline replay (`.pcap` / `.json`) |
| `Ctrl+S` | Save human-readable text report (`.txt`) |
| `Ctrl+Shift+C` | Export CSV (`.csv`) |
| `Ctrl+Shift+J` | Save session JSON (`.json`) |
| `Esc` | Clear filter / table selection |
| `F1` | Show keyboard shortcuts |
| `Ctrl+Q` | Quit (automatically restores Wi-Fi if capturing) |

## Architecture & Security

See [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) for the full module diagram, privilege-separation design, binary Radiotap/802.11 header parser, and modulo-4096 sequence-gap throughput analyzer details.

## Credits & License

- Built in the modern Linux desktop style of **[LinSSID-NG](https://github.com/nextbtop/linssid-ng)**.
- Created with **Gemini Neon**.
- Licensed under the **GNU General Public License v3.0 or later** (`GPL-3.0-or-later`). See [LICENSE](LICENSE) for full terms.
