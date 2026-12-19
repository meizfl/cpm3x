# Vendored source

Upstream: https://github.com/gkostka/lwext4
Commit: `b2d8fe025940cf4091fc40334aedd64d56034cdc`
Archive SHA256: `d6b059a647cdaf3b44ff3c02f259969864c0452406dc8f2de55a0041c6cfd52e`

The upstream LICENSE and per-file copyright/license notices are retained.
The complete ext4 feature set includes GPLv2 files (`ext4_extent.c` and
`ext4_xattr.c`); the original notices describe the applicable terms.

CPM3X modifications are marked in source and documented here:

- `ext4.c`, `ext4.h`: epoch-aware timestamp API, preserving the ext4 extra
  epoch bits instead of truncating dates after 2038.
- `ext4.c`, `ext4.h`: sparse file growth without allocating holes, clearing
  an existing partial block to prevent stale data after truncate/regrow.
- `ext4_extent.c`: advance from a hole to the next allocated extent when
  truncating sparse files; otherwise blocks could remain past the new EOF.
- `ext4_xattr.c`: treat a zero inline-xattr magic as absent attributes on
  lookup; retain errors for malformed nonzero headers.

The integration builds library sources directly, without running upstream
tools, scripts, examples or install targets. The dependency is offline and pinned.

Additional CPM3X changes:

- `ext4.c`: dynamically allocated device/mount registries replace the fixed
  two-volume limit. Mount objects keep stable addresses across registry growth.
- `ext4.c`, `ext4.h`: cache resize/query API; directory iteration records errors
  separately from EOF and validates name lengths before exposing a C string.
- `ext4_fs.c`: read-only access does not initialize lazy bitmaps/inode tables.
- `ext4_mkfs.c`: fixed-width label copy without C-string truncation warnings;
  native ext4 profile enables extended attributes. The 16-bit extra-inode-size
  fields use the correct endian conversion and reserve 32 bytes for timestamp
  epoch data instead of deriving the on-disk layout from sizeof(C struct).

Regression images are independently checked with e2fsprogs; see
`tests/ext4.py` and `tests/test_ext4.c`.
