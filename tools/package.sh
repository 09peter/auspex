#!/usr/bin/env bash
# Collect the built firmware into site/ for the web installer (GitHub Pages).
#
# The installer flashes four parts at their own offsets instead of one merged image:
# a merged image fills 0x9000-0xE000 (the NVS partition, where the saved game lives)
# with 0xFF, so every update would wipe the game. Parts leave NVS alone.
# auspex-full.bin is the merged image, for flashing by hand at 0x0 (wipes the save).
#
# Usage: tools/package.sh [version]      (run after: pio run -e amoled175)
set -euo pipefail
cd "$(dirname "$0")/.."

VER="${1:-$(grep -oE 'AUSPEX_VERSION "[^"]+"' src/version.h | cut -d'"' -f2)}"
B=.pio/build/amoled175
BOOT_APP0="$(find "$HOME/.platformio/packages" -name boot_app0.bin -path '*framework-arduinoespressif32*' | head -1)"
test -f "$B/firmware.bin" || { echo "build first: pio run -e amoled175" >&2; exit 1; }
test -f "$BOOT_APP0" || { echo "boot_app0.bin not found" >&2; exit 1; }

rm -rf site
mkdir -p site/firmware
cp -r web/index.html web/manifest.json web/img site/
cp "$B/bootloader.bin" site/firmware/bootloader.bin
cp "$B/partitions.bin" site/firmware/partitions.bin
cp "$BOOT_APP0" site/firmware/boot_app0.bin
cp "$B/firmware.bin" site/firmware/app.bin
python3 -m esptool --chip esp32s3 merge_bin -o site/firmware/auspex-full.bin \
    --flash_mode dio --flash_freq 80m --flash_size 16MB \
    0x0 "$B/bootloader.bin" 0x8000 "$B/partitions.bin" 0xe000 "$BOOT_APP0" 0x10000 "$B/firmware.bin"
sed -i "s/__VERSION__/${VER}/g" site/index.html site/manifest.json
echo "site/ ready (version ${VER})"
ls -la site site/firmware
