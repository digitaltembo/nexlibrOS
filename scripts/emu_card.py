#!/usr/bin/env python3
"""Build the local emulator's SD card from a folder such as fs_, when that folder has changed.

    python3 scripts/emu_card.py OUT.img SRC_DIR [--wiki]

The browser emulator holds the whole card in memory, so the card has little free space and leaves
out what SKIP lists: the saved library index, offline Wikipedia data (--wiki keeps it) and, when
books/ is a link to a device's own card, that card's second copy of the apps and system folders.
Links are followed and SRC_DIR is only read. For local use only: the website's card is made by
scripts/build_site.py.
"""

import argparse
import hashlib
import os
import sys
import tempfile
from pathlib import Path

import fat_image

WIKI = "apps/wikipedia/data"
# library.idx: the firmware rebuilds it in seconds, and a saved one may list files that have moved
SKIP = {".crosspoint/library.idx", "books/.crosspoint", "books/apps", "books/dictionaries", "books/sleep"}
SPARE = 32 << 20


def files(src, skip):
    """(relative path, file) for everything that goes on the card; empty folders are left out."""
    for folder, dirs, names in os.walk(src, followlinks=True):
        rel = Path(folder).relative_to(src)
        dirs[:] = sorted(d for d in dirs if (rel / d).as_posix() not in skip)
        for name in sorted(names):
            if name not in fat_image.SKIP and (rel / name).as_posix() not in skip:
                yield rel / name, Path(folder) / name


def card_size(sizes, folders):
    """Whole MB that hold files of these sizes. FAT16 has at most 65524 clusters, of 32 KB or less."""
    for cluster in (4 << 10, 8 << 10, 16 << 10, 32 << 10):
        total = SPARE + folders * cluster + sum(-(-n // cluster) * cluster for n in sizes)
        if total <= 65000 * cluster:
            break
    return -(-total >> 20) << 20


def main():
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("out", type=Path)
    ap.add_argument("src", type=Path)
    ap.add_argument("--wiki", action="store_true", help=f"include {WIKI}")
    args = ap.parse_args()
    if not args.src.is_dir():
        sys.exit(f"emu_card: not a directory: {args.src}")
    src = args.src.resolve()

    chosen = list(files(src, SKIP if args.wiki else SKIP | {WIKI}))
    digest, sizes = hashlib.sha256(Path(__file__).read_bytes()), []
    for rel, path in chosen:
        st = path.stat()
        digest.update(f"{rel}\0{path}\0{st.st_size}\0{st.st_mtime_ns}\n".encode())
        sizes.append(st.st_size)
    stamp = args.out.with_suffix(".stamp")
    if args.out.is_file() and stamp.is_file() and stamp.read_text() == digest.hexdigest():
        print(f"{args.out}: up to date with {args.src}")
        return

    args.out.parent.mkdir(parents=True, exist_ok=True)
    part = args.out.with_suffix(".part")
    try:
        with tempfile.TemporaryDirectory() as tmp:      # links only: fat_image reads through them
            for rel, path in chosen:
                link = Path(tmp) / rel
                link.parent.mkdir(parents=True, exist_ok=True)
                link.symlink_to(path)
            folders = sum(len(dirs) for _, dirs, _ in os.walk(tmp))
            bits, size = fat_image.write(part, tmp, card_size(sizes, folders))
        part.replace(args.out)
    except (OSError, ValueError) as e:
        part.unlink(missing_ok=True)
        sys.exit(f"emu_card: {e}")
    stamp.write_text(digest.hexdigest())
    print(f"{args.out}: {size >> 20} MB, FAT{bits}, {len(chosen)} files from {args.src}")


if __name__ == "__main__":
    main()
