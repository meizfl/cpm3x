"""Check native ELF imports against the explicitly reviewed provider table."""
from pathlib import Path
import re
import subprocess
import sys
root = Path(__file__).resolve().parent.parent
source = (root / "ports/newlib/program.c").read_text().split("static const exported exports[] = {", 1)[1].split("};", 1)[0]
source += (root / "ports/newlib/program_exports.inc").read_text()
exports = set(re.findall(r"EXPORT\((\w+)\)", source))
exports.update(re.findall(r'\{\s*"([^"]+)"', source))
failed = False
for name in sys.argv[1:]:
    result = subprocess.run(["nm", "-u", name], check=True, text=True, capture_output=True)
    imports = {line.split()[-1] for line in result.stdout.splitlines() if line.split()}
    missing = imports - exports
    if missing:
        print(f"{name}: unsupported imports: {', '.join(sorted(missing))}")
        failed = True
if failed:
    raise SystemExit(1)
print("PASS: native executable imports match the CPM3X provider ABI")
