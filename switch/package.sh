#!/usr/bin/env bash
# Stage the SD-card layout from build-switch/:
#   dist/SD_CARD/switch/SecretOfEvermore/{SecretOfEvermore.nro, assets/, mods/, config.ini}
# No copyrighted ROM data or personal saves are ever bundled into the release zip.
set -euo pipefail
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
BUILD="$ROOT/${BUILD_DIR:-build-switch}"
OUT="$ROOT/dist/SD_CARD/switch/SecretOfEvermore"
rm -rf "$ROOT/dist"
mkdir -p "$OUT"
cp "$BUILD/SecretOfEvermore.nro" "$OUT/"
if [ -d "$BUILD/assets" ]; then cp -r "$BUILD/assets" "$OUT/"; fi
if [ -d "$BUILD/mods" ]; then cp -r "$BUILD/mods" "$OUT/"; fi
if [ -f "$ROOT/switch/config.ini" ]; then cp "$ROOT/switch/config.ini" "$OUT/"; fi
if [ -f "$ROOT/logging.ini" ]; then cp "$ROOT/logging.ini" "$OUT/"; fi

cat > "$OUT/PUT_YOUR_ROM_HERE.txt" <<'TXT'
Copy your own legally dumped Secret of Evermore (USA) ROM here as:
  Secret of Evermore (U) [!].smc  (or soe.sfc / soe.smc)
Any .sfc/.smc name works; it is verified by SHA-256 at launch.
TXT

python3 -I -c "import shutil,sys; shutil.make_archive(sys.argv[1], 'zip', sys.argv[2], 'switch')" "$ROOT/dist/SecretOfEvermore-NX" "$ROOT/dist/SD_CARD"
echo "staged: $OUT"
ls -la "$OUT"
