#!/usr/bin/env bash
# GlassDesk USB-Kabel-Modus (ultra-low-latency, kein WLAN nötig!)
# Unterstützt Android (adb reverse) und iPad/iPhone (usbmuxd / iproxy).
set -euo pipefail

PORT="${1:-8080}"
echo "=== GlassDesk USB Bridge (Port ${PORT}) ==="

if command -v adb >/dev/null 2>&1 && adb devices 2>/dev/null | grep -qE '\tdevice$'; then
    echo "[USB] Android-Gerät erkannt -> richte 'adb reverse tcp:${PORT} tcp:${PORT}' ein..."
    adb reverse "tcp:${PORT}" "tcp:${PORT}"
    echo "[USB] Fertig! Öffne auf dem Android-Gerät im Browser: http://127.0.0.1:${PORT}/"
    exit 0
fi

if command -v iproxy >/dev/null 2>&1; then
    echo "[USB] Starte usbmuxd/iproxy-Bridge für iPad/iPhone (Port ${PORT})..."
    echo "      Hinweis: Für iPad-Safari über USB wird iPadOS USB-Ethernet/Personal Hotspot oder die native Xcode-App benötigt."
    exec iproxy "${PORT}:${PORT}"
fi

echo "[USB] Kein verbundenes Android-Gerät (adb) und kein 'iproxy' (libimobiledevice) gefunden."
echo "      Arch/CachyOS installieren mit: sudo pacman -S android-tools usbmuxd libimobiledevice"
exit 1
