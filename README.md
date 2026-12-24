# GlassDesk

> **Language:** **English** | [Deutsch](README.de.md)

**GlassDesk** turns your iPad (or any tablet) into a **true extended second monitor**, **Spotify HUD**, **Standby Desk Clock**, and **Live PC Telemetry Dashboard** for **Linux (Wayland / GNOME)** — with **zero Mac or Xcode required**.

---

## Features

- **True Extended Virtual Monitor (GNOME Wayland):** Creates a real virtual display via XDG Desktop Portal (`ScreenCast VIRTUAL` + `RemoteDesktop`) and streams it via **PipeWire** with zero-copy **TurboJPEG** (`libturbojpeg`) & low-latency WebSockets.
- **4-Way Monitor Docking:** Dock your virtual display **Left, Right, Above, or Below** your primary monitor directly from the iPad UI (via GNOME `gdctl`).
- **Auto-Hide Top Bar & Smart Spotify Drawer:** Top HUD auto-hides for clean fullscreen and reappears automatically when your PC mouse reaches the top edge of the iPad. An overlay Spotify drawer lets you control/search music without disconnecting the second screen, and dismisses instantly when your PC mouse enters the iPad.
- **Touch & Gesture Input:** Tap to click, drag, long-press for right-click, two-finger scroll.
- **Spotify HUD & App Mixer:** Live album cover, blurred backdrop, interactive seekbar, Shuffle/Loop, per-app PipeWire volume mixer, and in-app song search + 1-tap playback (Spotify Web API or `yt-dlp` fallback).
- **Standby / Desk Mode & Live PC Dashboard:** Monochrome smoked-glass fullscreen clock, Spotify mini-player, and real-time CPU, GPU (`nvidia-smi`), RAM, and LAN stats.
- **Experimental Audio Stream (Beta):** Stream live PC audio (`parec` -> `/ws-audio` -> Web Audio API) to the iPad speakers.
- **Bilingual UI (EN / DE):** Switchable between English and German right in the app.
- **Optional Native iPadOS App:** Complete SwiftUI + VideoToolbox + TLS/UDP project included in `ipad/`.

---

## Requirements (Arch / CachyOS Linux)

```bash
sudo pacman -S base-devel cmake ninja pkgconf openssl avahi ffmpeg libjpeg-turbo pipewire sdbus-c++ gtest playerctl wireplumber
```

- Desktop: **GNOME on Wayland** (with `xdg-desktop-portal-gnome` & `gdctl`)
- Optional for in-app search fallback: `yt-dlp`, `python3`

---

## Quick Start

### 1. Build & Test
```bash
cmake -S server -B server/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build server/build
ctest --test-dir server/build --output-on-failure
```

### 2. Allow LAN Port (if using `ufw`)
```bash
sudo ufw allow from 192.168.0.0/16 to any port 8080 proto tcp
```

### 3. Run the Server
```bash
./server/build/mss_server
```
*(Use `--mode test` for a 60 FPS test pattern without opening the GNOME portal dialog.)*

### 4. Open on your iPad
1. Open **Safari** on your iPad and go to `http://<YOUR-PC-IP>:8080`.
2. *(Recommended)* Tap **Share → Add to Home Screen** for a native fullscreen app experience.
3. Tap **Second Monitor** and approve the GNOME virtual display dialog on your PC.

---

## Optional: Direct Spotify In-App Search

To search Spotify's catalog directly inside the iPad app and play tracks with 1 tap via MPRIS:
1. Create a free app at [developer.spotify.com/dashboard](https://developer.spotify.com/dashboard).
2. Save your credentials to `~/.config/manu-second-screen/spotify.env`:
   ```env
   SPOTIFY_CLIENT_ID=your_client_id
   SPOTIFY_CLIENT_SECRET=your_client_secret
   ```

---

## Architecture Overview

- `server/` — Modular C++20 server (PipeWire capture, GNOME Portal virtual display, Zero-Copy TurboJPEG + `libx264` encoders, HTTP/WebSocket PWA server, TLS 1.3 control server, Avahi mDNS, `SystemMonitor`).
- `web/` — Monochrome smoked-glass PWA (English & German, zero frontend build step).
- `ipad/` — Optional native SwiftUI + VideoToolbox Xcode project.
- `scripts/` — In-app media search helper (`media_search.py`) and Mac export script.
- `protocol/` — Binary wire protocol specification (`PROTOCOL.md`).

## License

MIT — see [LICENSE](LICENSE).
