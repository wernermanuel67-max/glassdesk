#!/usr/bin/env bash
set -euo pipefail

ROOT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
OUT_ZIP="${ROOT_DIR}/ManuSecondScreen-iPad.zip"

python3 - "${ROOT_DIR}/ipad" "${OUT_ZIP}" <<'PY'
import os, sys, zipfile

src_dir, out_zip = sys.argv[1], sys.argv[2]
with zipfile.ZipFile(out_zip, "w", compression=zipfile.ZIP_DEFLATED) as zf:
    for top in ("ManuSecondScreen", "ManuSecondScreen.xcodeproj"):
        top_path = os.path.join(src_dir, top)
        for root, dirs, files in os.walk(top_path):
            dirs[:] = [d for d in dirs if d != "xcuserdata"]
            for f in files:
                if f == ".DS_Store":
                    continue
                full = os.path.join(root, f)
                rel = os.path.relpath(full, src_dir)
                zf.write(full, rel)
print(f"Export erstellt: {out_zip}")
PY
