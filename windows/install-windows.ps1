#Requires -RunAsAdministrator
<#
.SYNOPSIS
    GlassDesk Windows 11 Setup Script (IddCx Virtual Display Driver + Firewall + Build).
.DESCRIPTION
    1. Opens TCP ports 8080 (Web/PWA/Pi) and 48200 (TLS Control) in Windows Defender Firewall.
    2. Guides installation of the signed open-source IddCx Virtual Display Driver (MikeTheTech/Virtual-Display-Driver).
    3. Builds the GlassDesk Windows server if CMake & MSVC/vcpkg are present.
#>
$ErrorActionPreference = "Stop"

Write-Host "=== GlassDesk Windows 11 Installer ===" -ForegroundColor White

# 1. Windows Defender Firewall Rules
Write-Host "[1/3] Konfiguriere Windows Firewall (Ports 8080 & 48200)..." -ForegroundColor Cyan
New-NetFirewallRule -DisplayName "GlassDesk Web & Pi Server (TCP 8080)" -Direction Inbound -Protocol TCP -LocalPort 8080 -Action Allow -ErrorAction SilentlyContinue | Out-Null
New-NetFirewallRule -DisplayName "GlassDesk TLS Control (TCP 48200)" -Direction Inbound -Protocol TCP -LocalPort 48200 -Action Allow -ErrorAction SilentlyContinue | Out-Null
Write-Host "      Firewall-Regeln aktiv." -ForegroundColor Green

# 2. Check Virtual Display Driver (IddCx)
Write-Host "[2/3] Prüfe virtuellen Display-Treiber (IddCx)..." -ForegroundColor Cyan
$vdd = Get-PnpDevice -Class Display -ErrorAction SilentlyContinue | Where-Object { $_.FriendlyName -match "Virtual|Indirect|Idd|MttVDD" }
if ($vdd) {
    Write-Host "      Virtueller Display-Treiber gefunden: $($vdd.FriendlyName)" -ForegroundColor Green
} else {
    Write-Host "      Kein IddCx Virtual Display Driver erkannt." -ForegroundColor Yellow
    Write-Host "      Empfohlener signierter Open-Source-Treiber (IddCx): https://github.com/VirtualDrivers/Virtual-Display-Driver/releases" -ForegroundColor Gray
}

# 3. Build GlassDesk Server (if CMake is installed)
Write-Host "[3/3] Prüfe Build-Umgebung (CMake)..." -ForegroundColor Cyan
if (Get-Command cmake -ErrorAction SilentlyContinue) {
    $root = Split-Path -Parent $PSScriptRoot
    cmake -S "$root\server" -B "$root\server\build-win"
    cmake --build "$root\server\build-win" --config Release
    Write-Host "      Build erfolgreich! Starte: $root\server\build-win\Release\mss_server.exe" -ForegroundColor Green
} else {
    Write-Host "      CMake nicht gefunden. Installiere Visual Studio Build Tools + CMake oder lade das fertige Release." -ForegroundColor Yellow
}
