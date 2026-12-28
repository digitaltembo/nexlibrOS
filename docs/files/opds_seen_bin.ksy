doc: |
  Catalog books already offered by Get New Books, downloaded or skipped, so they
  are not offered again. Appended to by src/util/OpdsSync.cpp at
  /.crosspoint/opds_seen.bin. Only the last 16384 keys are read, or 2048
  on boards without PSRAM. A partial key at the end is ignored and overwritten. Deleting the file makes every
  skipped book count as new again.

meta:
  id: opds_seen_bin
  file-extension: opds_seen.bin
  endian: le

seq:
  - id: keys
    doc: |
      One or two per book. First FNV-1a 64 over "e", the server URL, 0x1f, and
      the entry's id (its download link when the feed gives no id). Then, when the
      author is known and the title is under 160 bytes, FNV-1a 64 over "b", the
      folded title, 0x1f, and the author's folded words in sorted order (see
      bookKey()). Files written before the second key was added stay valid.
    type: u8
    repeat: expr
    repeat-expr: _io.size / 8
