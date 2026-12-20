# Licensing

CPM3X project-authored code is licensed under GNU GPL version 3
(SPDX: GPL-3.0-only), except explicitly MIT-licensed public ABI declarations; see LICENSE. Existing third-party and historical source
notices remain in force and are not replaced by this project license.

- lwext4: per-file BSD-3-Clause and GPL-2.0-or-later notices; retained LICENSE.
- BusyBox: retained upstream GPL-2.0 notices; separate native executable,
  not linked into the kernel. Port interface declaration headers introduced
  for the native SDK use MIT notices; see their individual files.
- Newlib: mixed permissive licenses, retained COPYING.NEWLIB and file notices.
- GRUB 2: GPL-3.0-or-later and individual third-party file notices.
- xorriso/libburn/libisofs: retained upstream GPL and per-file licenses.
- CP/M, MP/M, CP/NET and contributed historical sources: retained original
  notices. Their inclusion as reference material does not relicense them.

Release images must be accompanied by corresponding source and notices for
all linked components. Dependency archives/revisions are recorded separately.

- mtools: retained upstream GPL and per-file notices.
- DejaVu Sans Mono boot font: retained Bitstream/DejaVu/Arev notices in
  vendor/console-font/LICENSE; this asset is not relicensed as project code.

Local lwext4 changes include checked sparse-placement hints, refreshing open
inode sizes and querying open-inode metadata. Newlib has CPM3X-only ABI types
for descriptor counts, inode/device identities and ownership fields. Upstream
file notices are retained; dependency archive hashes identify the original
archives, not these locally modified trees.
