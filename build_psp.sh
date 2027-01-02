#!/usr/bin/env bash
set -euo pipefail

# Build native PSP EBOOT.PBP inside WSL / Linux / Docker with pspdev installed.
SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
cd "$SCRIPT_DIR"

if ! command -v psp-cmake >/dev/null 2>&1; then
    echo "ERROR: psp-cmake not found. Ensure pspdev is installed and \$PSPDEV/bin is on PATH."
    exit 1
fi

REGEN_ASSETS=0
if [ "${1:-}" = "--regen-assets" ]; then
    REGEN_ASSETS=1
fi

SOURCE_DIR=""
for cand in \
    "${IWBTGR_SOURCE_DIR:-}" \
    "../IWBGTR 1.5.3. source" \
    "../IWBTGR Source 1.5.3 (1)/IWBGTR 1.5.3. source"
do
    if [ -n "$cand" ] && [ -d "$cand" ]; then
        SOURCE_DIR="$cand"
        break
    fi
done

if [ "$REGEN_ASSETS" -eq 1 ] || [ -n "$SOURCE_DIR" ]; then
    echo "[1/3] Regenerating PSP assets..."
    if [ -n "$SOURCE_DIR" ]; then
        python3 tools/convert_assets.py --source "$SOURCE_DIR"
    else
        python3 tools/convert_assets.py
    fi
else
    echo "[1/3] Using pre-generated assets/"
fi

echo "[2/3] Configuring & building EBOOT.PBP..."
psp-cmake -B build_psp -DCMAKE_BUILD_TYPE=Release
cmake --build build_psp -j"$(nproc 2>/dev/null || echo 4)"

echo "[3/3] Packaging dist/IWBTGR/ ..."
rm -rf dist/IWBTGR
mkdir -p dist/IWBTGR
cp build_psp/EBOOT.PBP dist/IWBTGR/EBOOT.PBP
if [ -f story_speedrun.tas ]; then cp story_speedrun.tas dist/IWBTGR/story_speedrun.tas; fi
cp -r assets dist/IWBTGR/assets
if [ -d data ]; then cp -r data dist/IWBTGR/data; fi

echo "DONE! Copy dist/IWBTGR/ to ms0:/PSP/GAME/IWBTGR/ (or open EBOOT.PBP in PPSSPP)."
