# Manu Second Screen

Echter erweiterter Zweitmonitor für ein iPad (8. Generation) an einem PC (primär **CachyOS Linux / GNOME Wayland**, später **Windows 11**).

## Architektur-Überblick
- **PC-Server (`server/`)**: C++20 + CMake, modular getrennt in Core, Netzwerk (TLS-Control + Low-Latency-UDP-Video + mDNS), Capture (PipeWire), H.264-Encoder (FFmpeg/`libx264`, optional Hardware-Fallback), Input-Injektion und plattformspezifische virtuelle Display-Module (`linux/` zuerst, `windows/` später).
- **iPad-Client (`ipad/`)**: Reines Swift / SwiftUI + `Network.framework` + `VideoToolbox` + `AVSampleBufferDisplayLayer` – **keine Drittanbieter-Bibliotheken**, komplett auf dem Linux-PC vorbereitet und nur zum Bauen/Signieren auf das MacBook Air übertragen.
- **Protokoll (`protocol/`)**: Gemeinsame Spezifikation für Discovery (`_manuscreen._tcp`), TLS-Steuerkanal, UDP-Video-Frames und Touch/Maus-Events.

Siehe [docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) für Details.

## Aktueller Stand
- [x] **Phase 1**: Systemanalyse, Architektur, Projektstruktur & Git-Initialisierung
- [ ] **Phase 2**: PC-Server Grundgerüst (C++20, CMake, TCP/TLS-Steuerkanal, Tests)
- [ ] **Phase 3**: Netzwerk, mDNS-Discovery & Auto-Reconnect
- [ ] **Phase 4**: iPad-App (SwiftUI UI + Netzwerkclient)
- [ ] **Phase 5**: Videoübertragung (Capture, H.264, UDP, VideoToolbox)
- [ ] **Phase 6**: Linux Virtueller Monitor (GNOME Mutter / XDG Portal + PipeWire)
- [ ] **Phase 7**: Windows 11 Indirect Display Driver (IddCx) – später
- [ ] **Phase 8**: Optimierung (Latenz, FPS, dynamische Bitrate)
- [ ] **Phase 9**: Mac-Transfer, Xcode-Signierung & iPad-Installation
