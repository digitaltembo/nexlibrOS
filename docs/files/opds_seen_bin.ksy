doc: |
  Catalog books already offered by Get New Books, downloaded or skipped, so they
  are not offered again. Appended to by src/util/OpdsSync.cpp at
  /.crosspoint/opds_seen.bin. Only the last 8192 entries are read. A partial
  entry at the end is ignored and overwritten. Deleting the file makes every
  skipped book count as new again.

meta:
  id: opds_seen_bin
  file-extension: opds_seen.bin
  endian: le

seq:
  - id: entries
    doc: |
      FNV-1a 64 over "e", the server URL, 0x1f, and the entry's id (its download
      link when the feed gives no id).
    type: u8
    repeat: expr
    repeat-expr: _io.size / 8
