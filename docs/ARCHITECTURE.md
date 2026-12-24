# Architektur – Manu Second Screen

## 1. Geprüfte Systemumgebung (CachyOS PC)
- **OS / Kernel**: CachyOS Linux, Kernel `7.4.0-2-cachyos`
- **Desktop / Display-Server**: GNOME auf **Wayland** (`XDG_SESSION_TYPE=wayland`)
- **CPU / RAM**: Intel Core i7-4770 (4 Kerne / 8 Threads @ 3.40 GHz), 16 GB RAM
- **GPU**: NVIDIA GeForce GT 1030 (GP108)
  - **Wichtig**: Die GP108 besitzt **kein NVENC** (nur NVDEC). Hardware-H.264-Encoding über NVIDIA ist auf dieser Karte nicht möglich.
  - **Konsequenz**: Primärer Encoder ist **`libx264`** (`ultrafast`, `tune=zerolatency`, Multi-Threading). Der Encoder wird jedoch über eine saubere Schnittstelle (`IVideoEncoder`) abstrahiert, sodass auf anderen GPUs (oder später unter Windows / neuer GPU) automatisch NVENC/VA-API/QSV genutzt werden kann.

## 2. Klare Abgrenzung: Streaming-Prototyp vs. Echter Erweiterter Monitor
| Merkmal | Streaming-Prototyp (Phase 5) | Echter erweiterter Monitor (Phase 6) |
| :--- | :--- | :--- |
| **Desktop-Verhalten** | Spiegelt Hauptmonitor oder sendet Testbild | Eigenständiger zweiter Monitor neben dem Hauptbildschirm |
| **Mausübergang** | Nur auf gespiegelter Fläche | Maus gleitet nahtlos über den Bildschirmrand aufs iPad |
| **Auflösung** | Gebunden an Hauptmonitor | Frei wählbar fürs iPad 8 (z. B. `1620x1215` oder `2160x1620`, 4:3) |
| **Linux-Technik** | PipeWire-Capture / Testquelle | GNOME Mutter `ScreenCast` (`RecordVirtual`) / XDG Portal `VIRTUAL` + `RemoteDesktop` Input |

## 3. Modulare Architektur

```text
+-------------------------------------------------------------------+
|                        PC-Server (C++20)                          |
|                                                                   |
|  +-----------------+   +-------------------+   +---------------+  |
|  | Config & State  |   | Discovery (mDNS)  |   | Control/Input |  |
|  | (JSON / CLI)    |   | Avahi (_manuscr.) |   | TCP + TLS 1.3 |  |
|  +-----------------+   +-------------------+   +-------+-------+  |
|                                                        |          |
|  +-----------------+   +-------------------+   +-------v-------+  |
|  | IVirtualDisplay |-->| IFrameCapture     |-->| IVideoEncoder |  |
|  | Linux: Mutter/  |   | Linux: PipeWire   |   | libx264 (CPU) |  |
|  |   XDG Portal    |   | (später: DXGI)    |   | (Opt: HW-Enc) |  |
|  | (später: IddCx) |   +-------------------+   +-------+-------+  |
|  +-----------------+                                   |          |
|           ^                                            v          |
|  +--------+--------+                           +-------+-------+  |
|  | IInputInjector  |                           | VideoStreamer |  |
|  | RemoteDesktop / |                           | UDP (RTP-like |  |
|  | uinput          |                           | + KeyframeReq)|  |
|  +-----------------+                           +---------------+  |
+-------------------------------------------------------------------+
                           | LAN / WLAN |
+--------------------------v----------------------------------------+
|                     iPad-Client (Swift / SwiftUI)                 |
|  - NWBrowser (Bonjour Discovery, nativ)                           |
|  - NWConnection (TLS Control + UDP Video, nativ)                  |
|  - VideoToolbox (A12 Hardware H.264 Decoder, <5 ms)               |
|  - AVSampleBufferDisplayLayer (60 FPS Vollbild)                   |
|  - Touch/Gesten -> Koordinaten-Mapping -> Control-Kanal           |
+-------------------------------------------------------------------+
```

## 4. Kritische Technologie-Entscheidung: Netzwerk & Video
Statt einer riesigen `libwebrtc`-Abhängigkeit (mehrere GB Build, komplizierte Xcode-Frameworks) nutzen wir ein schlankes, zweikanaliges Eigenprotokoll:
1. **Discovery**: mDNS/Bonjour (`_manuscreen._tcp`) über `avahi-client` (Linux) und `NWBrowser` (iPadOS).
2. **Steuer- & Input-Kanal**: **TCP + TLS 1.3** (OpenSSL ↔ `NWConnection`) für Pairing/Handshake, Auflösungs-/FPS-Aushandlung, Heartbeat, Latenz-Messung (Ping/Pong), Auto-Reconnect und Maus-/Touch-Events.
3. **Videokanal**: **UDP** mit leichtgewichtigem Fragmentierungs-Header (`frame_id`, `packet_idx`, `packet_count`, `pts_us`, `flags`). Bei Paketverlust fordert das iPad über den Steuerkanal sofort ein IDR-Keyframe an (kein TCP-Head-of-Line-Blocking!).
4. **Spätere USB-Erweiterung**: Durch saubere Trennung von Transport und Protokoll kann später `usbmuxd` (Lightning-Tunnel über localhost-Port) ohne Änderung an Encoder oder UI ergänzt werden.

## 5. Virtueller Monitor unter CachyOS (GNOME Wayland)
- **Primärweg**: GNOME Mutter unterstützt virtuelle Monitore nativ über D-Bus (`org.gnome.Mutter.ScreenCast` / XDG Desktop Portal `ScreenCast` mit `source_type = VIRTUAL`) gekoppelt mit PipeWire-Streaming und `RemoteDesktop`-Input-Injektion.
  - **Vorteil**: Kein Root, keine Kernel-Treiber-Hacks, funktioniert sauber mit NVIDIA + Wayland, Monitor erscheint direkt in den GNOME-Anzeigeeinstellungen.
- **Fallback**: Kernel-Modul `vkms` (auf Kernel `7.4.0-2-cachyos` bereits vorhanden) – nur falls Mutter-Virtual-Outputs unerwartete Grenzen zeigen.
- **Windows 11 (später, Phase 7)**: Eigener `IddCx`-Treiber unter `server/src/display/windows/`. Die gesamte Core- und Netzwerklogik bleibt unverändert.

## 6. Minimierung der MacBook-Air-Nutzung
- **100 % Code-Entwicklung auf CachyOS**: Alle `.swift`-Dateien, Assets und die komplette `ManuSecondScreen.xcodeproj/project.pbxproj` werden auf Linux erstellt und in Git versioniert.
- **Null Drittanbieter-Pakete auf iOS**: Nur Apple-Systemframeworks (`SwiftUI`, `Network`, `VideoToolbox`, `AVFoundation`, `CoreMedia`). Kein CocoaPods, kein SPM-Download, kein Build-Troubleshooting.
- **Am MacBook Air (Phase 9) nur 4 kurze Schritte**:
  1. Repo per `git clone` / USB-Stick kopieren.
  2. `ManuSecondScreen.xcodeproj` in Xcode öffnen.
  3. Unter *Signing & Capabilities* eigene Apple-ID (Personal Team) wählen.
  4. iPad per Lightning anschließen → **Run (⌘R)** → fertig.
