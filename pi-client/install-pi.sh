#!/usr/bin/env bash
# GlassDesk Raspberry Pi 3/4/5 Native KMS/DRM Client + HDMI TV Audio 1-Click Installer
# Usage: ./install-pi.sh <PC_IP> [WIDTH] [HEIGHT] [FPS] [BITRATE_KBPS] [DOCK]
set -euo pipefail

PC_IP="${1:-192.168.178.50}"
WIDTH="${2:-1920}"
HEIGHT="${3:-1080}"
FPS="${4:-60}"
BITRATE="${5:-4500}"
DOCK="${6:-left}"

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
INSTALL_DIR="/home/${USER}/glassdesk-pi"

echo "=== GlassDesk Raspberry Pi Installer (PC=${PC_IP}, ${WIDTH}x${HEIGHT}@${FPS}Hz) ==="
sudo apt-get update
sudo apt-get install -y g++ pkg-config libsdl2-dev libavcodec-dev libavutil-dev alsa-utils python3

mkdir -p "${INSTALL_DIR}"
cp "${SCRIPT_DIR}/glassdesk_pi.cpp" "${SCRIPT_DIR}/tv_audio.py" "${INSTALL_DIR}/"
chmod +x "${INSTALL_DIR}/tv_audio.py"

echo "[1/3] Kompiliere nativen KMS/DRM H.264 Client..."
g++ -O3 -std=c++17 "${INSTALL_DIR}/glassdesk_pi.cpp" -o "${INSTALL_DIR}/glassdesk_pi" \
    $(pkg-config --cflags --libs sdl2 libavcodec libavutil) -lpthread

echo "[2/3] Richte glassdesk-pi.service (HDMI-Monitor) ein..."
sudo tee /etc/systemd/system/glassdesk-pi.service >/dev/null <<EOF
[Unit]
Description=GlassDesk Native KMS/DRM Virtual Monitor Client
After=network-online.target
Wants=network-online.target

[Service]
Type=simple
User=${USER}
SupplementaryGroups=video render input
Environment=SDL_VIDEODRIVER=kmsdrm
ExecStart=${INSTALL_DIR}/glassdesk_pi ${PC_IP} 8080 ${WIDTH} ${HEIGHT} ${FPS} ${BITRATE} ${DOCK}
Restart=always
RestartSec=2

[Install]
WantedBy=multi-user.target
EOF

echo "[3/3] Richte glassdesk-tv-audio.service (HDMI TV-Audio) ein..."
sudo tee /etc/systemd/system/glassdesk-tv-audio.service >/dev/null <<EOF
[Unit]
Description=GlassDesk Pi HDMI TV Audio Receiver
After=network-online.target sound.target
Wants=network-online.target

[Service]
Type=simple
User=${USER}
SupplementaryGroups=audio
ExecStart=/usr/bin/python3 ${INSTALL_DIR}/tv_audio.py ${PC_IP} 8080 plughw:CARD=vc4hdmi,DEV=0
Restart=always
RestartSec=2

[Install]
WantedBy=multi-user.target
EOF

sudo systemctl daemon-reload
sudo systemctl enable --now glassdesk-pi.service glassdesk-tv-audio.service
echo "Fertig! Beide Dienste laufen."
