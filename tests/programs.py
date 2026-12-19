"""Exercise native C ports of supplied programs through the command processor.

Python is test orchestration only; runtime, tools and applications are C99.
"""
import os
from pathlib import Path
import subprocess
import sys
import tempfile

shell, sortfl, killdu, tohex, fromhex = map(lambda s: str(Path(s).resolve()), sys.argv[1:])


def run(root, program, *args, data=b"", success=True):
    result = subprocess.run(
        [shell, "--root", str(root), program, *args], input=data,
        stdout=subprocess.PIPE, stderr=subprocess.PIPE, timeout=30,
    )
    assert (result.returncode == 0) == success, (args, result.returncode, result.stderr)
    return result.stdout


with tempfile.TemporaryDirectory(prefix="cpm3x-programs-") as temporary:
    root = Path(temporary)
    lines = [f"{n:06d}-".encode() + b"x" * (300 + n % 17) for n in range(1600, -1, -1)]
    result = run(root, sortfl, data=b"\n".join(lines))
    assert result == b"\n".join(sorted(lines)) + b"\n"
    long_line = b"z" * 100000
    result = run(root, killdu, data=b"a\na\nb\nb\n" + long_line + b"\n" + long_line)
    assert result == b"a\nb\n" + long_line + b"\n"
    assert run(root, sortfl, data=b"") == b""
    assert run(root, killdu, data=b"\n\nx\nx") == b"\nx\n"

    # More than 65,536 old 32-byte blocks; long native name and all byte values.
    payload = bytes(range(256)) * 8193 + b"\x00\x1a\xff"
    name = "native input with long name.bin"
    (root / name).write_bytes(payload)
    assert name.encode() + b"\n" in run(root, "DIR", "A:*.bin")
    encoded = run(root, tohex, "A:" + name)
    assert encoded.startswith(b";X20"), encoded[:24]
    (root / "encoded.hex").write_bytes(encoded)
    run(root, fromhex, "A:encoded.hex", "A:decoded.bin")
    assert (root / "decoded.bin").read_bytes() == payload

    # Original contributed format, including its 16-bit additive checksum.
    small = bytes(range(32))
    (root / "small.bin").write_bytes(small)
    golden = b";200000" + small.hex().encode() + b"0210\n;0000010001\n"
    assert run(root, tohex, "--legacy", "A:small.bin") == golden
    (root / "legacy.hex").write_bytes(golden)
    run(root, fromhex, "A:legacy.hex", "A:legacy.bin")
    assert (root / "legacy.bin").read_bytes() == small
    run(root, fromhex, "A:legacy.hex", "A:legacy.bin", success=False)
    assert (root / "legacy.bin").read_bytes() == small

    for index, bad in enumerate((b"", b";X", encoded[:50], encoded[:-30], b";ff0000", golden.replace(b"0210", b"0211"))):
        (root / "bad.hex").write_bytes(bad)
        output = f"bad-{index}.bin"
        run(root, fromhex, "A:bad.hex", "A:" + output, success=False)
        assert not (root / output).exists()

    # Malformed inherited state is rejected; --root deliberately starts fresh.
    environment = dict(os.environ, CPM3X_STATE="1;0;0;999999999999999999999999999:x")
    result = subprocess.run([sortfl], env=environment, input=b"", capture_output=True, timeout=5)
    assert result.returncode != 0

print("contributed programs: sorting, duplicate removal, >2MiB hex round-trip, legacy format and malformed input passed")
