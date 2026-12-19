"""Behavioral integration tests for native CCP/utility ports."""
import hashlib
import os
from pathlib import Path
import subprocess
import sys
import tempfile

shell, sortfl = (str(Path(p).resolve()) for p in sys.argv[1:])


def run(root, command, *, data=b"", success=True, environment=None):
    result = subprocess.run([shell, "--root", str(root), "-c", command], input=data,
                            capture_output=True, timeout=20, env=environment)
    assert (result.returncode == 0) == success, (command, result.returncode, result.stdout, result.stderr)
    return result


with tempfile.TemporaryDirectory(prefix="cpm3x-commands-") as temporary:
    root = Path(temporary)
    binary = bytes(range(256)) * 20
    (root / "source.bin").write_bytes(binary)
    (root / "output.bin").write_bytes(b"old")
    run(root, "PIP output.bin=source.bin[OV]")
    assert (root / "output.bin").read_bytes() == binary
    assert not list(root.glob(".cpm3x-tmp-*"))
    (root / "text.txt").write_bytes(b"a\tbc\nZ\fQ\n")
    run(root, "PIP transformed.txt=text.txt[UT4F]")
    assert (root / "transformed.txt").read_bytes() == b"A   BC\nZQ\n"
    (root / "a.txt").write_bytes(b"hello\x1aignored")
    (root / "b.txt").write_bytes(b"world")
    run(root, "PIP joined.txt=a.txt,b.txt")
    assert (root / "joined.txt").read_bytes() == b"helloworld"
    run(root, "PIP output.bin=a.txt,missing-file", success=False)
    assert (root / "output.bin").read_bytes() == binary
    (root / "copies").mkdir()
    (root / "FIRST.TXT").write_bytes(b"first")
    (root / "SECOND.TXT").write_bytes(b"second")
    run(root, "PIP copies/=*.TXT[O]")
    assert (root / "copies" / "FIRST.TXT").read_bytes() == b"first"
    assert (root / "copies" / "SECOND.TXT").read_bytes() == b"second"
    if hasattr(os, "link"):
        os.link(root / "source.bin", root / "alias.bin")
        run(root, "PIP alias.bin=source.bin[O]")
        assert (root / "source.bin").read_bytes() == binary

    run(root, "SET text.txt [RO,SYS,ARCHIVE]")
    run(root, "PIP text.txt=b.txt", success=False)
    run(root, "SET text.txt [RW,DIR,NOARCHIVE] ! PIP text.txt=b.txt")
    assert (root / "text.txt").read_bytes() == b"world"
    run(root, "SET A: [RO] ! COPY b.txt blocked.txt", success=False)
    assert not (root / "blocked.txt").exists()

    (root / "protected.txt").write_bytes(b"private")
    run(root, "SET protected.txt [PASSWORD=one,PROTECT=READ]")
    run(root, "TYPE protected.txt", success=False)
    assert run(root, "SET DEFAULT=one ! TYPE protected.txt").stdout == b"private"
    run(root, "SET DEFAULT=wrong ! TYPE protected.txt", success=False)
    if hasattr(os, "getxattr"):
        assert os.getxattr(root / "protected.txt", "user.cpm3x.password") == b"\x80" + hashlib.sha256(b"one").digest()

    fallback = dict(os.environ, CPM3X_NO_XATTR="1")
    (root / "fallback.txt").write_bytes(b"fallback")
    run(root, "SET fallback.txt [PASSWORD=abc,PROTECT=READ]", environment=fallback)
    run(root, "TYPE fallback.txt", environment=fallback, success=False)
    result = run(root, "SET DEFAULT=abc ! REN renamed.txt=fallback.txt ! TYPE renamed.txt", environment=fallback)
    assert result.stdout == b"fallback"

    run(root, 'SUBMIT parameters.SUB "a.txt" "copied name.txt" x x x x x x x b.txt', success=False)
    (root / "parameters.SUB").write_text('COPY "$1" "$2"\nTYPE "${10}"\n')
    result = run(root, 'SUBMIT parameters.SUB "a.txt" "copied name.txt" x x x x x x x b.txt')
    assert result.stdout == b"world"
    assert (root / "copied name.txt").read_bytes() == (root / "a.txt").read_bytes()

    # CCP automatic SUB dispatch, case folding, search order, user-zero lookup.
    (root / "automatic.sub").write_text('TYPE "$1"\n')
    assert run(root, 'AUTOMATIC b.txt').stdout == b"world"
    (root / "search").mkdir()
    (root / "search" / "FINDME.SUB").write_text('TYPE A:b.txt\n')
    assert run(root, f'MOUNT B {root / "search"} ! SETDEF B: ! FINDME').stdout == b"world"
    (root / "shared.SUB").write_text('TYPE A:b.txt\n')
    # Child contexts inherit the password, drive protection and SETDEF options.
    assert run(root, f'SET DEFAULT=one ! "{shell}" -c "TYPE protected.txt"').stdout == b"private"
    run(root, f'SET A: [RO] ! "{shell}" -c "COPY b.txt child-blocked.txt"', success=False)
    assert not (root / "child-blocked.txt").exists()
    assert b"SUB" in run(root, f'SETDEF [ORDER=SUB] ! "{shell}" -c GETDEF').stdout

    # Per-process, per-drive current directories; absolute drive paths reset cwd.
    run(root, "MKDIR hierarchy ! MKDIR hierarchy/deeper")
    assert run(root, "CD hierarchy/deeper ! CD .. ! PWD").stdout == b"A:/hierarchy\n"
    assert run(root, "CD hierarchy ! CD A:/ ! PWD").stdout == b"A:/\n"
    assert run(root, "CD hierarchy ! CD ../../.. ! PWD").stdout == b"A:/\n"
    assert run(root, f'CD hierarchy ! "{shell}" -c PWD').stdout == b"A:/hierarchy\n"
    run(root, "CD hierarchy ! COPY A:/b.txt local.txt")
    assert (root / "hierarchy/local.txt").read_bytes() == b"world"
    assert run(root, f'MOUNT B {root / "search"} ! CD hierarchy ! B: ! PWD ! A: ! PWD').stdout == b"B:/\nA:/hierarchy\n"
    run(root, "INITDIR")
    assert (root / "System/Services/Runlevels").is_dir()
    assert (root / "System/Config/OpenRC/conf.d").is_dir()
    assert (root / "Users/Root").is_dir()
    assert not (root / "etc").exists()

    (root / "edit.txt").write_bytes(b"alpha\nbeta\n")
    run(root, "ED edit.txt", data=b"#a\nb\nfalpha\x1a\n-5d\nigamma\x1a\nb\n#t\ne\n")
    assert (root / "edit.txt").read_bytes() == b"gamma\nbeta\n"
    assert (root / "edit.BAK").read_bytes() == b"alpha\nbeta\n"
    run(root, "ED new.txt", data=b"i\nhello\n\x1a\ne\n")
    assert (root / "new.txt").read_bytes() == b"hello\n"
    run(root, "ED edit.txt", data=b"#a\nb\n#d\nq\n")
    assert (root / "edit.txt").read_bytes() == b"gamma\nbeta\n"
    assert not list(root.glob(".cpm3x-tmp-*"))

    def ihex(address, kind, data):
        values = bytes([len(data), address >> 8, address & 255, kind]) + data
        return ":" + values.hex() + f"{(-sum(values)) & 255:02x}\n"

    (root / "program.hex").write_text(ihex(0x100, 0, bytes(range(16))) + ihex(0, 1, b""))
    run(root, "HEXCOM program.hex program.COM")
    assert (root / "program.COM").read_bytes() == bytes(range(16))
    (root / "bad.hex").write_text(":0101000000ff\n:00000001ff\n")
    run(root, "HEXCOM bad.hex program.COM", success=False)
    assert (root / "program.COM").read_bytes() == bytes(range(16))
    assert b"00 01 02 03" in run(root, "DUMP program.COM").stdout

    pip = Path(shell).parent / "PIP.COM"
    if pip.exists():
        completed = subprocess.run([str(pip), "standalone.bin=source.bin[O]"], cwd=root,
                                   capture_output=True, timeout=5)
        assert completed.returncode == 0, completed.stderr
        assert (root / "standalone.bin").read_bytes() == binary
    (root / "native-tool.COM").write_bytes(b"old executable")
    (root / "native-tool.COM").chmod(0o751)
    run(root, "PIP native-tool.COM=source.bin[O]")
    assert (root / "native-tool.COM").stat().st_mode & 0o777 == 0o751
    run(root, "REN b.txt=a.txt", success=False)
    assert (root / "b.txt").read_bytes() == b"world"

    (root / "unordered.txt").write_bytes(b"c\na\nb\n")
    run(root, f'GET unordered.txt ! PUT sorted.txt ! "{sortfl}" ! PUT CONSOLE ! GET CONSOLE')
    assert (root / "sorted.txt").read_bytes() == b"a\nb\nc\n"
    result = subprocess.run([shell, "--root", str(root)], input=b"eXiT\nCOPY b.txt forbidden.txt\n", capture_output=True, timeout=5)
    assert result.returncode == 0
    assert not (root / "forbidden.txt").exists()
print("commands: PIP/ED/SET/SUBMIT/GET/PUT/HEXCOM, metadata fallback and error preservation passed")
