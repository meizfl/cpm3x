"""Independent ext4 oracle: e2fsprogs, no loop device, mount or root access."""
from pathlib import Path
import shutil
import subprocess
import sys
import tempfile
import re
import struct
from datetime import datetime, timezone

program = str(Path(sys.argv[1]).resolve())
for tool in ("mkfs.ext4", "e2fsck", "debugfs"):
    if not shutil.which(tool):
        print("SKIP: ext4 test requires " + tool)
        sys.exit(77)

with tempfile.TemporaryDirectory(prefix="cpm3x-ext4-") as temporary:
    root = Path(temporary)
    for block in (1024, 4096, "native"):
        image = root / f"ext4-{block}.img"
        with image.open("wb") as stream:
            stream.truncate(128 * 1024 * 1024)
        if block != "native":
            subprocess.run(["mkfs.ext4", "-q", "-F", "-b", str(block), "-I", "256",
                            "-O", "^metadata_csum_seed,^orphan_file", str(image)], check=True)
        subprocess.run([program, str(image), "format" if block == "native" else "write"], check=True, timeout=30)
        checked = subprocess.run(["e2fsck", "-f", "-n", str(image)], capture_output=True, timeout=30)
        assert checked.returncode == 0, (checked.stdout, checked.stderr)
        result = subprocess.run(["debugfs", "-R", "cat /docs/message.txt", str(image)],
                                check=True, capture_output=True)
        assert result.stdout == b"ext4 native C\n", result.stdout
        result = subprocess.run(["debugfs", "-R", "stat /docs/message.txt", str(image)],
                                check=True, capture_output=True)
        # Decode raw inode words by the Linux ext4 on-disk specification.
        # Some e2fsprogs releases format unsigned low words incorrectly.
        raw = re.search(rb"mtime: 0x([0-9a-f]+):([0-9a-f]+)", result.stdout)
        assert raw, result.stdout
        low, extra = (int(word, 16) for word in raw.groups())
        signed_low = low if low < 2**31 else low - 2**32
        decoded = signed_low + (extra & 3) * 2**32
        assert datetime.fromtimestamp(decoded, timezone.utc).year == 2100, result.stdout
        subprocess.run([program, str(image), "orphan-crash"], check=True, timeout=30)
        crashed = image.read_bytes()
        # ext4 superblock s_last_orphan is at byte 0xe8. Both on-disk list
        # nodes remain allocated until native mount recovery or e2fsck.
        assert struct.unpack_from("<I", crashed, 1024 + 0xe8)[0] != 0
        subprocess.run([program, str(image), "read"], check=True, timeout=30)
        assert image.read_bytes() == crashed, "read-only mount changed pending orphans"
        head = struct.unpack_from("<I", crashed, 1024 + 0xe8)[0]
        for corruption in ("cycle", "reserved"):
            bad = root / f"orphan-bad-{block}-{corruption}.img"
            bad.write_bytes(crashed)
            command = (f"set_inode_field <{head}> dtime {head}" if corruption == "cycle"
                       else "set_super_value last_orphan 2")
            subprocess.run(["debugfs", "-w", "-R", command, str(bad)],
                           check=True, capture_output=True)
            if corruption == "cycle":
                inode = subprocess.run(["debugfs", "-R", f"stat <{head}>", str(bad)],
                                       check=True, capture_output=True)
                dtime = re.search(rb"dtime:\s+0x([0-9a-f]+)", inode.stdout)
                assert dtime and int(dtime.group(1), 16) == head, inode.stdout
            refused = subprocess.run([program, str(bad), "orphan-recover"], capture_output=True, timeout=5)
            assert refused.returncode != 0, "corrupt orphan list was accepted"
            raw_bad = bad.read_bytes()
            assert struct.unpack_from("<H", raw_bad, 1024 + 0x3a)[0] & 2, "failed recovery marked volume clean"
            result = subprocess.run(["debugfs", "-R", "cat /docs/message.txt", str(bad)],
                                    check=True, capture_output=True)
            assert result.stdout == b"ext4 native C\n", result.stdout
        oracle = root / f"orphan-oracle-{block}.img"
        oracle.write_bytes(crashed)
        repaired = subprocess.run(["e2fsck", "-f", "-y", str(oracle)], capture_output=True, timeout=30)
        assert repaired.returncode in (0, 1), (repaired.stdout, repaired.stderr)
        assert struct.unpack_from("<I", oracle.read_bytes(), 1024 + 0xe8)[0] == 0
        subprocess.run([program, str(image), "orphan-recover"], check=True, timeout=30)
        recovered = image.read_bytes()
        assert struct.unpack_from("<I", recovered, 1024 + 0xe8)[0] == 0
        checked = subprocess.run(["e2fsck", "-f", "-n", str(image)], capture_output=True, timeout=30)
        assert checked.returncode == 0, (checked.stdout, checked.stderr)
        for checked_image in (image, oracle):
            result = subprocess.run(["debugfs", "-R", "cat /docs/message.txt", str(checked_image)],
                                    check=True, capture_output=True)
            assert result.stdout == b"ext4 native C\n", result.stdout
        journal_blocks = subprocess.run(["debugfs", "-R", "blocks <8>", str(image)],
                                        check=True, capture_output=True)
        blocks = [int(value) for value in journal_blocks.stdout.split()]
        assert blocks
        actual_block = 4096 if block == "native" else block
        bitmap = bytearray(image.stat().st_size // 512)
        for physical in blocks:
            first = physical * actual_block // 512
            bitmap[first:first + actual_block // 512] = bytes([1]) * (actual_block // 512)
        journal_map = root / "journal-sectors.bin"
        journal_map.write_bytes(bitmap)
        subprocess.run([program, str(image), "orphan-journal-crash", str(journal_map)],
                       check=True, timeout=30)
        # The orphan superblock update is still only in the committed log;
        # the home block has not been checkpointed. Mount must replay it.
        assert struct.unpack_from("<I", image.read_bytes(), 1024 + 0xe8)[0] == 0
        subprocess.run([program, str(image), "orphan-recover"], check=True, timeout=30)
        checked = subprocess.run(["e2fsck", "-f", "-n", str(image)], capture_output=True, timeout=30)
        assert checked.returncode == 0, (checked.stdout, checked.stderr)
        subprocess.run([program, str(image), "rename-journal-crash", str(journal_map)],
                       check=True, timeout=30)
        rename_oracle = root / f"rename-oracle-{block}.img"
        shutil.copyfile(image, rename_oracle)
        repaired = subprocess.run(["e2fsck", "-f", "-y", str(rename_oracle)], capture_output=True, timeout=30)
        assert repaired.returncode in (0, 1), (repaired.stdout, repaired.stderr)
        subprocess.run([program, str(image), "rename-recover"], check=True, timeout=30)
        checked = subprocess.run(["e2fsck", "-f", "-n", str(image)], capture_output=True, timeout=30)
        assert checked.returncode == 0, (checked.stdout, checked.stderr)
        for checked_image in (image, rename_oracle):
            result = subprocess.run(["debugfs", "-R", "cat /rename-cut-to", str(checked_image)],
                                    check=True, capture_output=True)
            assert result.stdout == b"committed replacement", result.stdout
        before = image.read_bytes()
        subprocess.run([program, str(image), "read"], check=True, timeout=30)
        assert image.read_bytes() == before, "read-only mount changed image"
print("ext4: 1K/4K blocks, journal, sparse >4GiB, truncate/regrow, xattrs and year 2100 passed")
