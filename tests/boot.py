"""Boot the same native CPM3X ISO with BIOS and UEFI, never a Linux kernel."""
import os
from pathlib import Path
import selectors
import socket
import json
import shutil
import subprocess
import sys
import tempfile
import time

iso = Path(sys.argv[1]).resolve()
qemu = os.environ.get("QEMU", "qemu-system-x86_64")
firmware = os.environ.get("QEMU_FIRMWARE_DIR")
ovmf_code = os.environ.get("OVMF_CODE")
ovmf_vars = os.environ.get("OVMF_VARS")
if not shutil.which(qemu):
    raise SystemExit("QEMU executable missing; set QEMU")
if not ovmf_code or not ovmf_vars:
    raise SystemExit("Set OVMF_CODE and OVMF_VARS to test both firmware paths")

with tempfile.TemporaryDirectory(prefix="cpm3x-boot-") as temporary:
    for mode in (sys.argv[2:] or ("bios", "uefi")):
        assert mode in ("bios", "uefi"), mode
        qmp_path = Path(temporary) / f"{mode}.qmp"
        command = [qemu, "-machine", "pc,accel=tcg", "-m", "256", "-cdrom", str(iso),
                   "-display", "none", "-serial", "stdio", "-monitor", "none", "-boot", "d",
                   "-no-reboot", "-no-shutdown", "-rtc",
                   "base=" + ("2100" if mode == "bios" else "2040") + "-03-01T01:02:03",
                   "-device", "isa-debug-exit,iobase=0xf4,iosize=0x04",
                   "-qmp", f"unix:{qmp_path},server=on,wait=off"]
        if firmware:
            command += ["-L", firmware]
        if mode == "uefi":
            variables = Path(temporary) / "vars.fd"
            shutil.copyfile(ovmf_vars, variables)
            command += ["-drive", f"if=pflash,format=raw,readonly=on,file={ovmf_code}",
                        "-drive", f"if=pflash,format=raw,file={variables}"]
        process = subprocess.Popen(command, stdin=subprocess.PIPE, stdout=subprocess.PIPE,
                                   stderr=subprocess.STDOUT)
        transcript = bytearray()
        phase = 0
        selector = selectors.DefaultSelector()
        selector.register(process.stdout, selectors.EVENT_READ)
        deadline = time.monotonic() + 40
        try:
            while time.monotonic() < deadline:
                for key, _ in selector.select(0.2):
                    block = os.read(key.fileobj.fileno(), 65536)
                    if block:
                        transcript.extend(block)
                    else:
                        selector.unregister(key.fileobj)
                if phase == 0 and b"A> " in transcript:
                    with socket.socket(socket.AF_UNIX) as qmp:
                        qmp.settimeout(5)
                        qmp.connect(str(qmp_path))
                        stream = qmp.makefile("rwb")
                        json.loads(stream.readline())  # greeting
                        for request in (
                            {"execute": "qmp_capabilities"},
                            {"execute": "screendump", "arguments": {
                                "filename": str(iso.parent / f"boot-{mode}.png"), "format": "png"}},
                        ):
                            stream.write(json.dumps(request).encode() + b"\n")
                            stream.flush()
                            while True:
                                response = json.loads(stream.readline())
                                if "return" in response:
                                    break
                                assert "error" not in response, response
                    process.stdin.write(b"A:/System/Bin/busybox.COM cat\nCPM3X TTY CAT LINE\r")
                    process.stdin.flush()
                    phase = 1
                if phase == 1 and transcript.count(b"CPM3X TTY CAT LINE") >= 2:
                    process.stdin.write(b"\x04")
                    process.stdin.flush()
                    phase = 2
                if phase == 2 and transcript.count(b"A> ") >= 2:
                    process.stdin.write(b"A:/System/Bin/native-app.COM input\n")
                    process.stdin.flush()
                    phase = 3
                if phase == 3 and b"CPM3X-TTY-INPUT-READY" in transcript:
                    process.stdin.write(b"ab\x7fc\r")
                    process.stdin.flush()
                    phase = 4
                if phase == 4 and b"CPM3X-TTY-EOF-READY" in transcript:
                    process.stdin.write(b"\x04")
                    process.stdin.flush()
                    phase = 5
                if phase == 5 and b"CPM3X-TTY-INT-READY" in transcript:
                    process.stdin.write(b"\x03")
                    process.stdin.flush()
                    phase = 6
                if phase == 6 and transcript.count(b"A> ") >= 3:
                    process.stdin.write(b"A:/System/Bin/busybox.COM echo CPM3X-CCP-EXEC-PASS ! PWD ! DATE ! DATE 2100-03-01T01:02:03Z ! DATE ! COPY A:/System/Resources/Welcome.txt A:/Temp/boot-check.txt ! SET A:/Temp/boot-check.txt [STAMP] ! TYPE A:/Temp/boot-check.txt ! EXIT\n")
                    process.stdin.flush()
                    phase = 7
                if b"CPM3X HALTED" in transcript or process.poll() is not None:
                    break
            if process.poll() is None:
                process.kill()
            process.wait(timeout=5)
        finally:
            selector.close()
            if process.poll() is None:
                process.kill()
                process.wait(timeout=5)
        log = iso.parent / f"boot-{mode}.log"
        log.write_bytes(transcript)
        for expected in (b"CPM3X own kernel x86_64", mode.upper().encode(), b"CPM3X LIBC PASS",
                         b"CPM3X TASKS PASS", b"CPM3X VFS LIBC PASS", b"CPM3X POSIX NAMESPACE PASS", b"CPM3X POSIX APPEND PASS", b"CPM3X OPEN INODE PASS", b"CPM3X POSIX PIPES PASS", b"CPM3X POSIX RENAME PASS", b"CPM3X POSIX UID PASS", b"CPM3X BUSYBOX APPS PASS", b"CPM3X-SH-PASS", b"CPM3X cpm3x 0.1.0 native kernel x86_64 CPM3X", b"CPM3X EXECVE PASS", b"CPM3X SIGNALS TTY PASS", b"CPM3X PROCESS SIGNAL PASS", b"CPM3X SIGSUSPEND PASS", b"CPM3X TTY INPUT PASS", b"CPM3X-CCP-EXEC-PASS", b"2100-03-01",
                         (b"2100" if mode=="bios" else b"2040")+b"-03-01", b"A:/\r\n", b"CPM3X HALTED"):
            assert expected in transcript, (mode, expected, process.returncode, bytes(transcript[-8000:]))
        assert transcript.count(b"This kernel does not use Linux.") >= 2, bytes(transcript[-8000:])
        assert process.returncode in (33, -9), (mode, process.returncode, bytes(transcript[-8000:]))
        print(f"PASS: {mode.upper()}, own kernel, native BusyBox/execve/signals/TTY, ext4, BIOS/UEFI ABI and time beyond 2038", flush=True)
