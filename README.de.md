# GlassDesk

> **Sprache:** [English](README.md) | **Deutsch**

**GlassDesk** verwandelt dein iPad (oder jedes Tablet) in einen **echten erweiterten Zweitmonitor**, ein **Spotify HUD**, einen **Standby Desk-Modus** und ein **Live PC-Dashboard** für **Linux (Wayland / GNOME)** – komplett **ohne Mac und ohne Xcode**.

---

## Funktionen

- **Echter erweiterter virtueller Monitor (GNOME Wayland):** Erzeugt über das XDG Desktop Portal (`ScreenCast VIRTUAL` + `RemoteDesktop`) einen eigenständigen virtuellen Bildschirm und streamt ihn per **PipeWire** mit Zero-Copy **TurboJPEG** (`libturbojpeg`) und Low-Latency-WebSockets.
- **4-Wege-Andocken:** Positioniere den Zweitmonitor direkt aus der iPad-App **Links, Rechts, Oben oder Unten** neben deinem Hauptmonitor (über GNOME `gdctl`).
- **Automatisches Aus-/Einblenden & Spotify-Overlay:** Die obere Leiste im Zweitmonitor blendet sich automatisch aus und erscheint wieder, sobald dein PC-Mauszeiger oben an den Rand fährt. Ein ausklappbares Spotify-Overlay ermöglicht Musiksteuerung & Suche, ohne den Zweitmonitor zu trennen – und schließt sich sofort, sobald die PC-Maus aufs iPad wandert.
- **Touch- & Gesten-Steuerung:** Tippen für Klick, Ziehen, langes Drücken für Rechtsklick, 2-Finger-Scrollen.
- **Spotify HUD & App-Mixer:** Live-Albumcover, Blur-Hintergrund, interaktive Zeitleiste, Shuffle/Loop, PipeWire-Lautstärkemixer pro App sowie In-App-Songsuche mit 1-Tap-Wiedergabe (Spotify Web API oder `yt-dlp`-Fallback).
- **Desk-Modus & Live PC-Dashboard:** Schlichter Schwarz-Grau-Rauchglas-Look mit großer Uhr, Spotify Mini-Player sowie Live-Werten für CPU, GPU (`nvidia-smi`), RAM und LAN.
- **Experimenteller Audio-Stream (Beta):** Streamt PC-Ton live (`parec` → `/ws-audio` → Web Audio API) an die iPad-Lautsprecher.
- **Zweisprachige Oberfläche (DE / EN):** Direkt in den Einstellungen zwischen Deutsch und Englisch umschaltbar.
- **Optionale native iPadOS-App:** Vollständiges SwiftUI + VideoToolbox + TLS/UDP Xcode-Projekt im Ordner `ipad/`.

---

## Voraussetzungen (Arch / CachyOS Linux)

```bash
sudo pacman -S base-devel cmake ninja pkgconf openssl avahi ffmpeg libjpeg-turbo pipewire sdbus-c++ gtest playerctl wireplumber
```

- Desktop: **GNOME auf Wayland** (mit `xdg-desktop-portal-gnome` & `gdctl`)
- Optional für Such-Fallback ohne Spotify-API: `yt-dlp`, `python3`

---

## Schnellstart

### 1. Bauen & Testen
```bash
cmake -S server -B server/build -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo
cmake --build server/build
ctest --test-dir server/build --output-on-failure
```

### 2. Port im lokalen WLAN freigeben (falls `ufw` aktiv ist)
```bash
sudo ufw allow from 192.168.0.0/16 to any port 8080 proto tcp
```

### 3. Server starten
```bash
./server/build/mss_server
```
*(Mit `--mode test` kannst du ein 60-FPS-Testbild ohne GNOME-Dialog testen.)*

### 4. Auf dem iPad öffnen
1. **Safari** öffnen → `http://<DEINE-PC-IP>:8080` aufrufen.
2. *(Empfohlen)* **Teilen → Zum Home-Bildschirm** für echtes randloses Vollbild.
3. **Zweitmonitor** tippen und den GNOME-Freigabedialog am PC bestätigen.

---

## Optional: Direkte Spotify-Suche in der App

Für direkte Katalogsuche & 1-Tap-Wiedergabe in Spotify über MPRIS:
1. Kostenlose App unter [developer.spotify.com/dashboard](https://developer.spotify.com/dashboard) anlegen.
2. Zugangsdaten in `~/.config/manu-second-screen/spotify.env` speichern:
   ```env
   SPOTIFY_CLIENT_ID=deine_client_id
   SPOTIFY_CLIENT_SECRET=dein_client_secret
   ```

## Lizenz

MIT – siehe [LICENSE](LICENSE).
