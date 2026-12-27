#!/usr/bin/env bash
# GlassDesk v2.0 – 1-Click Linux Installer (Arch/CachyOS, Debian/Ubuntu, Fedora)
set -euo pipefail

REPO_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
echo "=== GlassDesk v2.0 Linux Installer ==="

if command -v pacman >/dev/null 2>&1; then
    echo "[1/4] Installiere Abhängigkeiten (Arch / CachyOS)..."
    PORTAL_PKG="xdg-desktop-portal-gtk"
    case "${XDG_CURRENT_DESKTOP:-}" in
        *GNOME*)    PORTAL_PKG="xdg-desktop-portal-gnome" ;;
        *KDE*|*Plasma*) PORTAL_PKG="xdg-desktop-portal-kde kscreen" ;;
        *Hyprland*) PORTAL_PKG="xdg-desktop-portal-hyprland" ;;
        *sway*|*Sway*|*wlroots*) PORTAL_PKG="xdg-desktop-portal-wlr wlr-randr" ;;
        *COSMIC*)   PORTAL_PKG="xdg-desktop-portal-cosmic" ;;
        *)          PORTAL_PKG="xdg-desktop-portal-gtk xorg-xrandr" ;;
    esac
    # shellcheck disable=SC2086
    sudo pacman -S --needed --noconfirm cmake ninja gcc pkgconf openssl libjpeg-turbo x264 pipewire sdbus-cpp avahi gtest playerctl wireplumber libayatana-appindicator python-gobject ${PORTAL_PKG}
elif command -v apt-get >/dev/null 2>&1; then
    echo "[1/4] Installiere Abhängigkeiten (Debian / Ubuntu)..."
    sudo apt-get update
    sudo apt-get install -y cmake ninja-build g++ pkg-config libssl-dev libturbojpeg0-dev libx264-dev libpipewire-0.3-dev libsdbus-c++-dev libavahi-client-dev libgtest-dev playerctl gir1.2-ayatanaappindicator3-0.1 python3-gi x11-xserver-utils
elif command -v dnf >/dev/null 2>&1; then
    echo "[1/4] Installiere Abhängigkeiten (Fedora)..."
    sudo dnf install -y cmake ninja-build gcc-c++ pkgconf openssl-devel turbojpeg-devel x264-devel pipewire-devel sdbus-cpp-devel avahi-devel gtest-devel playerctl libayatana-appindicator-gtk3 python3-gobject xrandr
fi

echo "[2/4] Kompiliere GlassDesk C++20 Server..."
cmake -S "${REPO_DIR}/server" -B "${REPO_DIR}/server/build" -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build "${REPO_DIR}/server/build" -j
ctest --test-dir "${REPO_DIR}/server/build" --output-on-failure

echo "[3/4] Richte systemd Autostart & GNOME App-Launcher ein..."
mkdir -p "${HOME}/.config/systemd/user" "${HOME}/.local/share/applications" "${HOME}/.config/autostart"

cat > "${HOME}/.config/systemd/user/manu-second-screen.service" <<EOF
[Unit]
Description=GlassDesk Server (Extended Virtual Monitors, TV/iPad Audio & Control Center)
After=graphical-session.target pipewire.service

[Service]
Type=simple
Environment=PATH=${HOME}/.local/bin:/usr/local/bin:/usr/bin:/bin
ExecStart=${REPO_DIR}/server/build/mss_server --web-root ${REPO_DIR}/web
Restart=on-failure
RestartSec=2

[Install]
WantedBy=graphical-session.target
EOF

cat > "${HOME}/.local/share/applications/glassdesk-control.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=GlassDesk Control
Comment=Zentrale Steuerung für PC, iPad & Raspberry Pi TV
Exec=xdg-open http://127.0.0.1:8080/control.html
Icon=${REPO_DIR}/web/icon.svg
Categories=Utility;Settings;
Terminal=false
EOF

cat > "${HOME}/.config/autostart/glassdesk-tray.desktop" <<EOF
[Desktop Entry]
Type=Application
Name=GlassDesk Tray
Exec=/usr/bin/python3 ${REPO_DIR}/scripts/glassdesk_tray.py
Icon=${REPO_DIR}/web/icon.svg
Terminal=false
X-GNOME-Autostart-enabled=true
EOF

systemctl --user daemon-reload
systemctl --user enable --now manu-second-screen.service
update-desktop-database "${HOME}/.local/share/applications" 2>/dev/null || true

echo "[4/4] Fertig! Öffne GlassDesk Control: http://127.0.0.1:8080/control.html"
