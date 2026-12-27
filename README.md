# GlassDesk v2.0

**Turn any iPad, tablet, browser, or Raspberry Pi into a true extended virtual monitor — with ultra-low-latency streaming, HDMI TV & iPad wireless speakers, Spotify HUD, and a unified smoked-glass Control Center.**

> *Verwandle jedes iPad, Tablet, jeden Browser oder einen Raspberry Pi in einen echten erweiterten Zweitmonitor – inklusive kabelloser TV- & iPad-Audio-Ausgabe, Spotify-HUD und zentraler Control-App.*

---

## Why GlassDesk? (Comparison)

| Feature | **GlassDesk v2.0** | Spacedesk | Deskreen | Weylus |
|---|:---:|:---:|:---:|:---:|
| **True Extended Virtual Monitor (Wayland/GNOME)** | Yes (PipeWire + Portal) | Windows only | Virtual plug needed | Mirror / X11 |
| **Multi-Device Simultaneous (iPad + Pi 3 TV)** | Yes (1..N independent screens) | Yes | Mirror only | No |
| **Zero-Install iPad / Tablet Client (Safari PWA)** | Yes (no Mac / Xcode needed) | Native app | Yes | Yes |
| **Native 78 KB Raspberry Pi KMS/DRM H.264 Client** | Yes (1080p @ 60 FPS) | No | No | No |
| **Live Wireless Audio (Pi HDMI TV + iPad Speakers)** | Yes (independent gain + smart mute) | No | No | No |
| **Visual Drag-&-Drop Monitor Editor + QR/PIN Pairing** | Yes | Basic | QR only | QR only |
| **Spotify HUD + App-Mixer + Live PC Telemetry** | Yes | No | No | No |
| **100% Open Source (MIT)** | Yes | Proprietary | AGPL | AGPL |

---

## Architecture

```mermaid
flowchart LR
    PC["Linux (GNOME Wayland / PipeWire)<br/>or Windows 11 (DXGI + IddCx)"] --> Server["GlassDesk C++20 Server<br/>(libx264 · TurboJPEG · WebSockets · PCM Audio)"]
    Server -->|"MJPEG / H.264 WebCodecs<br/>Touch + Keyboard + Audio"| iPad["iPad / Tablet / Phone<br/>(Safari PWA · Zero Install)"]
    Server -->|"H.264 Annex-B (MSSH)<br/>48 kHz HDMI Audio"| Pi["Raspberry Pi 3/4/5<br/>(Native KMS/DRM + OpenGL ES 2)"]
    Server -->|"REST API + Drag-&-Drop Layout<br/>QR/PIN · Smart Audio"| Control["GlassDesk Control Center<br/>& Linux System Tray"]
```

---

## Supported Linux Desktops (Top 10)

GlassDesk auto-detects your active desktop environment (`scripts/display_layout.py`) and uses its native display & portal backend:

| # | Desktop Environment / WM | Session | Virtual Monitor / Capture | Layout & Drag-&-Drop Backend |
|---:|---|---|---|---|
| 1 | **GNOME** (45–51+) | Wayland | `xdg-desktop-portal-gnome` (`ScreenCast VIRTUAL`) | `gdctl` |
| 2 | **KDE Plasma** (5 / 6) | Wayland / X11 | `xdg-desktop-portal-kde` (`ScreenCast VIRTUAL`) | `kscreen-doctor` |
| 3 | **Hyprland** | Wayland | `xdg-desktop-portal-hyprland` + `hyprctl output create headless` | `hyprctl` |
| 4 | **Sway** | Wayland | `xdg-desktop-portal-wlr` + `swaymsg create_output` | `swaymsg` |
| 5 | **COSMIC** (Pop!_OS) | Wayland | `xdg-desktop-portal-cosmic` | `cosmic-randr` |
| 6 | **Cinnamon** (Linux Mint) | X11 / Wayland | Portal / X11 | `xrandr` |
| 7 | **XFCE** | X11 | Portal / X11 | `xrandr` |
| 8 | **MATE** | X11 | Portal / X11 | `xrandr` |
| 9 | **LXQt** | X11 / Wayland | Portal / wlroots | `xrandr` / `wlr-randr` |
| 10 | **Budgie / i3 / Wayfire / Labwc / Niri** | X11 / Wayland | Portal / wlroots | `xrandr` / `wlr-randr` |

---

## Key Features (v2.0)

- **True Extended Desktop (Multi-Monitor):** Creates native virtual displays via GNOME XDG Desktop Portal (`ScreenCast VIRTUAL` + `RemoteDesktop`) on Linux and DXGI/IddCx on Windows 11.
- **Visual Drag-&-Drop Monitor Editor:** Arrange your PC, iPad, and Raspberry Pi TV monitors freely with magnetic edge snapping right in `GlassDesk Control` (`http://127.0.0.1:8080/control.html`).
- **QR-Code & 4-Digit Pairing PIN:** Scan to connect instantly over LAN, with optional 4-digit PIN protection and 1-click device disconnect / Pi reconnect pause.
- **Smart Wireless Audio Routing:** Stream 48 kHz Stereo PC audio independently to your **TV (Pi 3 HDMI)** and/or **iPad speakers**, with individual 0–150% volume gain sliders and optional **Smart-Mute** for your PC headset.
- **WebCodecs H.264 + TurboJPEG:** Hardware-accelerated H.264 decoding (`MSSH`) in modern browsers and native Raspberry Pi KMS/DRM client, with automatic fallback to SIMD TurboJPEG (`MSSJ`).
- **Full Touch, Scroll & Keyboard Forwarding:** Tap, drag, 2-finger scroll, long-press right-click, and on-screen/Bluetooth keyboard input mapped directly to Wayland keysyms.
- **USB Cable Mode:** Optional `scripts/usb_bridge.sh` for ultra-low-latency Android (`adb reverse`) and iPad (`usbmuxd`/`iproxy`) tethering.
- **Smoked-Glass UI & System Tray:** Monochrome dark smoked-glass aesthetic (`DE` / `EN`), in-monitor Spotify drawer with search, PipeWire per-app mixer, Live PC Dashboard, and native GNOME System Tray (`scripts/glassdesk_tray.py`).

---

## Quick Start

### 1. Linux (CachyOS / Arch, Ubuntu / Debian, Fedora)
```bash
git clone https://github.com/wernermanuel67-max/glassdesk.git
cd glassdesk
./install.sh
```
Open **GlassDesk Control** from your app menu or visit `http://127.0.0.1:8080/control.html`.

### 2. iPad / Tablet / Any Browser
1. Scan the **QR-Code** in GlassDesk Control (or open `http://<PC-IP>:8080/`).
2. Tap **Verbinden / Connect** (optional: *Share -> Add to Home Screen* for fullscreen PWA mode).

### 3. Raspberry Pi 3 / 4 / 5 (Native 1080p60 HDMI Monitor + TV Audio)
```bash
git clone https://github.com/wernermanuel67-max/glassdesk.git
cd glassdesk/pi-client
./install-pi.sh <PC-IP> 1920 1080 60 4500 left
```

### 4. Windows 11 (Preview)
Run PowerShell as Administrator:
```powershell
.\windows\install-windows.ps1
```

---

## Project Structure

- `server/` — Modular C++20 server (`WebServer`, `ControlServer` TLS 1.3, `PipeWireCapture`, `DxgiCapture`, `LinuxPortalDisplay`, `WinVirtualDisplay`, `X264Encoder`, `TurboJpegEncoder`, `SystemMonitor`) + GTest suite.
- `web/` — Monochrome smoked-glass PWA (`index.html`, `control.html`, `app.js`, `control.js`, `qrcode.js`, `style.css`).
- `pi-client/` — Ultra-lightweight native ARM64 C++ KMS/DRM H.264 client (`glassdesk_pi.cpp`) + HDMI TV Audio receiver (`tv_audio.py`) + 1-click installer.
- `scripts/` — Linux System Tray (`glassdesk_tray.py`), USB bridge (`usb_bridge.sh`), Spotify search helper (`media_search.py`).
- `windows/` — Windows 11 PowerShell installer & IddCx virtual display setup.
- `packaging/aur/` — Arch / CachyOS `PKGBUILD`.
- `ipad/` — Optional native SwiftUI + VideoToolbox Xcode project.

## License
MIT — see [LICENSE](LICENSE).
