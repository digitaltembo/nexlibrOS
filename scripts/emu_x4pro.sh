#!/bin/bash
# Run the x4pro build in the esp32sim submodule's emulator, natively or in the browser.
#
#   scripts/emu_x4pro.sh serve [CARD]            stage the build and card, serve esp32sim's page and open it
#   scripts/emu_x4pro.sh web [CARD]              only stage them; prints how to serve the page
#   scripts/emu_x4pro.sh cli [esp32sim args...]  boot the build in the native emulator with the card
#   scripts/emu_x4pro.sh sd BOOKS_DIR [SIZE_MB]  build .pio/emu/x4pro-sd.img (MBR + FAT) holding BOOKS_DIR
#
# CARD is a folder or a card image. Without it the card is a copy of the checkout's fs_ folder
# (scripts/emu_card.py, rebuilt when fs_ changes; EMU_WIKI=1 adds its Wikipedia data), or
# x4pro-sd.img when there is no fs_. The emulator never writes to the folder. EMU_PORT: default 8790.
#
# Build the firmware first (pio run -e x4pro) and the emulator (cargo build --release in esp32sim;
# tools/wasm-build.sh there for the page). The card is written by scripts/fat_image.py: FAT16 up
# to 2 GB, FAT32 above; without SIZE_MB it is sized to fit.
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SIM="$ROOT/esp32sim"
BUILD="$ROOT/.pio/build/x4pro"
BOOT_APP0="$HOME/.platformio/packages/framework-arduinoespressif32/tools/partitions/boot_app0.bin"
CARD="$ROOT/.pio/emu/x4pro-sd.img"
PORT="${EMU_PORT:-8790}"
PAGE="run.html?wasm&fw=x4pro"

need() { for f in "$@"; do [ -f "$f" ] || { echo "missing: $f" >&2; exit 1; }; done; }

# Point CARD at the card to use: the given folder or image, else fs_, else the image `sd` built.
pick_card() {
  local from="${1:-}"
  if [ -z "$from" ] && [ -d "$ROOT/fs_" ]; then from="$ROOT/fs_"; fi
  if [ -d "$from" ]; then
    CARD="$ROOT/.pio/emu/x4pro-folder.img"
    python3 "$ROOT/scripts/emu_card.py" "$CARD" "$from" ${EMU_WIKI:+--wiki}
  elif [ -n "$from" ]; then
    need "$from"
    CARD="$(cd "$(dirname "$from")" && pwd)/$(basename "$from")"
  fi
}

case "${1:-}" in
  sd)
    books="${2:?usage: $0 sd BOOKS_DIR [SIZE_MB]}"
    [ -d "$books" ] || { echo "not a directory: $books" >&2; exit 1; }
    mkdir -p "$(dirname "$CARD")"
    python3 "$ROOT/scripts/fat_image.py" "$CARD" "$books" ${3:+"$3"}
    ;;
  web|serve)
    pick_card "${2:-}"
    need "$BUILD/bootloader.bin" "$BUILD/partitions.bin" "$BUILD/firmware.bin" "$BOOT_APP0" "$CARD" "$SIM/web/wasm/esp32sim.wasm"
    # web/wasm/fw/.gitignore ignores everything it does not list: none of this is committed
    dest="$SIM/web/wasm/fw/local/x4pro"; mkdir -p "$dest"
    cp "$BUILD/bootloader.bin" "$BUILD/partitions.bin" "$BUILD/firmware.bin" "$BOOT_APP0" "$dest/"
    ln -sf "$CARD" "$dest/sd.img"      # a link: the card can be large
    cat > "$SIM/web/wasm/fw/x4pro.json" <<'EOF'
{
 "board": "xteink-x4pro",
 "flash_mb": 16,
 "psram_mb": 8,
 "files": {
  "rom": "esp32s3_rev0_rom.elf",
  "bootloader": "local/x4pro/bootloader.bin",
  "ptable": "local/x4pro/partitions.bin",
  "app": "local/x4pro/firmware.bin",
  "sd": "local/x4pro/sd.img"
 },
 "flash_at": { "0xe000": "local/x4pro/boot_app0.bin" },
 "_note": "Local only (not committed): scripts/emu_x4pro.sh web"
}
EOF
    if [ "$1" = serve ]; then exec python3 "$ROOT/scripts/emu_serve.py" "$SIM/web" "$PORT" "$PAGE"; fi
    echo "serve:  python3 \"$ROOT/scripts/emu_serve.py\" \"$SIM/web\" $PORT"
    echo "open:   http://127.0.0.1:$PORT/$PAGE"
    ;;
  cli)
    shift
    pick_card
    need "$BUILD/bootloader.bin" "$BUILD/partitions.bin" "$BUILD/firmware.bin" "$BOOT_APP0" "$CARD" "$SIM/target/release/esp32sim"
    cd "$SIM"
    exec ./target/release/esp32sim --board xteink-x4pro --boot rom --rom web/wasm/fw/esp32s3_rev0_rom.elf \
      --bootloader "$BUILD/bootloader.bin" --ptable "$BUILD/partitions.bin" --app "$BUILD/firmware.bin" \
      --flash-at "0xe000=$BOOT_APP0" --sd "$CARD" "$@"
    ;;
  *)
    sed -n '2,15p' "$0" | sed 's/^# \{0,1\}//'; exit 2
    ;;
esac
