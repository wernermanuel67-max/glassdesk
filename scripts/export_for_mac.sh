#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_ZIP="${ROOT_DIR}/ManuSecondScreen-iPad.zip"

rm -f "${OUT_ZIP}"
(cd "${ROOT_DIR}/ipad" && zip -r "${OUT_ZIP}" ManuSecondScreen ManuSecondScreen.xcodeproj -x "*.DS_Store" "*xcuserdata*")
echo "Export erstellt: ${OUT_ZIP}"
