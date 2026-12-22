#!/usr/bin/env bash
set -euo pipefail

# Build native PSP EBOOT.PBP inside WSL / Linux / Docker with pspdev installed.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

if ! command -v psp-cmake >/dev/null 2>&1; then
    echo "ERROR: psp-cmake not found. Ensure pspdev is installed and \$PSPDEV/bin is on PATH."
    exit 1
fi

echo "[1/3] Regenerating PSP assets..."
python3 tools/convert_assets.py

echo "[2/3] Configuring & building EBOOT.PBP..."
psp-cmake -B build-psp -DCMAKE_BUILD_TYPE=Release
cmake --build build-psp -j"$(nproc 2>/dev/null || echo 4)"

echo "[3/3] Packaging dist-psp/IWBTGR/ ..."
rm -rf dist-psp/IWBTGR
mkdir -p dist-psp/IWBTGR
cp build-psp/EBOOT.PBP dist-psp/IWBTGR/EBOOT.PBP
cp -r assets dist-psp/IWBTGR/assets
if [ -d data ]; then cp -r data dist-psp/IWBTGR/data; fi

echo "DONE! Copy dist-psp/IWBTGR/ to ms0:/PSP/GAME/IWBTGR/ (or open EBOOT.PBP in PPSSPP)."
