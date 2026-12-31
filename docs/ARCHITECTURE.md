# AirMeter Architecture

AirMeter is a clean-slate C++20 and pure Qt6 Widgets passive Wi-Fi throughput meter for Linux (Wayland and X11), designed in the modern desktop architecture of **LinSSID-NG**.

## Module Overview

```mermaid
flowchart LR
  subgraph Kernel["Linux Kernel & Daemons"]
    NL["cfg80211 / nl80211"]
    PCAP["AF_PACKET / Monitor RX"]
    NM["NetworkManager / iwd (D-Bus)"]
    SYS["/sys/class/net + rfkill"]
  end

  subgraph Helper["Privileged Helper (pkexec, zero Qt)"]
    CH["airmeter-capture-helper\n(libnl3 + libpcap + poll EOF watchdog)"]
  end

  subgraph Core["airmeter_core (pure C++20 + QtCore, no GUI)"]
    CM["ChannelMath (2.4 / 5 / 6 GHz)"]
    IE["IeParser + OuiDatabase"]
    RT["RadiotapParser + Dot11Parser"]
    AN["SeqTracker + ThroughputAnalyzer"]
    EX["ReportExporter (.txt / .csv / .json)"]
  end

  subgraph Backend["airmeter_backend"]
    SC["Nl80211Reader + DbusScanTrigger"]
    DG["AdapterDiagnostics (PCIe/USB model & driver)"]
    CC["CaptureController"]
    RP["PcapReader + ReplayController"]
  end

  subgraph App["airmeter (Qt6 GUI + --cli)"]
    MW["MainWindow"]
    RTBL["RouterTableModel + Proxy + SignalBarDelegate"]
    GR["ThroughputGraphWidget (QPainter)"]
    CD["DirectionCardWidget (DL / UL)"]
    DR["DiagnosticsDrawer"]
    CLI["CliRunner"]
  end

  NL --> SC
  NM --> SC
  SYS --> DG
  NL <--> CH
  PCAP --> CH
  CH -->|"Header-only binary stream"| CC
  CC --> RT --> AN
  RP --> RT
  IE --> SC
  CM --> SC
  CM --> CC
  AN --> EX
  SC --> MW
  DG --> MW
  CC --> MW
  RP --> MW
  MW --> RTBL
  MW --> GR
  MW --> CD
  MW --> DR
  AN --> CLI
```

## Key Design Decisions

### 1. Wayland-Safe Privilege Separation & Guaranteed Restore
Running an entire Qt GUI as `root` breaks Wayland session access and expands the attack surface. In AirMeter:
- The Qt6 GUI process **never runs as root**.
- Pre-capture router discovery runs 100% unprivileged using `nl80211` `GET_SCAN` and NetworkManager / `iwd` D-Bus triggers.
- Live monitor capture runs through a minimal standalone C++20 helper (`airmeter-capture-helper`, linking only `libnl-3`, `libnl-genl-3`, and `libpcap` — zero Qt dependency) launched via `pkexec --disable-internal-agent`.
- **Two-stage monitor setup:** First brings the base interface down and creates a dedicated virtual monitor interface (`airmon0`, required for Intel `iwlwifi` / `iwlmvm` and cleanest on `mt76`/`ath9k`). If a USB driver rejects virtual monitor creation, it automatically falls back to in-place `NL80211_IFTYPE_MONITOR`.
- **Bulletproof `poll()` EOF watchdog + RAII `MonitorGuard`:** The helper multiplexes `pcap_get_selectable_fd()` and `STDIN_FILENO` in a single `poll()` loop. Clicking **Stop**, closing the window, pressing `Ctrl+C`, or an unexpected UI crash closes stdin immediately, causing the helper to close `pcap`, remove `airmon0`, restore `NL80211_IFTYPE_STATION` + `IFF_UP` on the base adapter, and exit with zero extra Polkit prompts — after which `CaptureController` re-enables NetworkManager `Managed = true`.

### 2. Header-Only Privacy & High-Rate Native Parsing
- Inside `airmeter-capture-helper`, `libpcap` captures with `snaplen = 512` (enough for Beacon/ProbeResp IEs). Control frames (`type 1`) are dropped immediately, and Data / QoS Data frames (`type 2, subtype 0/8`) are sliced to `Radiotap + 40 B` before writing to stdout while preserving the true full on-air `wireLen` from `pcap_pkthdr::len`.
- Encrypted Data payloads never cross the pipe, unencrypted 802.1X/EAPOL frames (`LLC/SNAP 0x888E`) and bad-FCS frames (`radiotap.flags.badfcs`) are explicitly excluded, and native C++ struct parsing scales to `100,000+` frames/sec with minimal CPU usage and zero Wireshark/`tshark` dependency.

### 3. Per-TID Deduplication & Reliability Self-Checks
- `SeqTracker` maintains a per-QoS-TID 12-bit modulo-4096 window (`256` seq lookback) to deduplicate retransmissions without dropping frames whose initial attempt was missed, recover late out-of-order BlockAck arrivals, and measure forward sequence gaps (`<= 512`).
- `ThroughputAnalyzer` subtracts estimated per-MPDU overhead (`24/26 B` MAC + `0/4 B` FCS + `64 B` CCMP/LLC/IP/TCP), automatically tracks the busiest device (including randomized MACs), and flags `Moderate` (`>5%` loss) or `UNRELIABLE` (`>15%` loss or heavy reverse TCP ACKs while forward throughput reads `<0.5 Mbps`).
- Active-period averaging uses `throughput >= max(0.5 Mbps, 10% * Peak_1s)` so short speed bursts inside longer capture windows are never diluted by idle lead-in or cool-down seconds.

### 4. Adapter Diagnostics & Offline Replay
- `AdapterDiagnostics` resolves PCIe and USB Wi-Fi hardware model names natively from Linux `sysfs` + `pci.ids`/`usb.ids`, inspects the active kernel driver (`iwlwifi`, `mt76`, `ath9k`, `rtw88`, etc.), checks `NL80211_IFTYPE_MONITOR` support, and pairs that with `IeParser`'s decoded VHT/HE beamforming flags to present honest pre-capture compatibility guidance.
- `ReplayController` supports both offline Radiotap `.pcap`/`.pcapng` files (via `libpcap`) and `airmeter-session` v1 `.json` files (with optional deterministic OUI-preserving MAC anonymization).
