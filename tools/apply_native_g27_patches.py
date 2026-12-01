"""Apply the port's 0001–0090 patches, native wheel 0091 and follow-up 0092."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
runtime = root / "ps3recomp"
pin = "4e8f3ca87a3e1d87bb83b8b7e9348fe2685cd514"
def git(*args, data=None, check=True):
    return subprocess.run(["git", "-C", str(runtime), *args], input=data,
                          check=check, capture_output=True)
assert git("rev-parse", "HEAD").stdout.decode().strip() == pin, "Unexpected runtime pin"
assert not git("status", "--porcelain").stdout, "Runtime already modified; use a clean checkout"
patches = sorted((root / "patches").glob("*.patch"))
wheel = [p for p in patches if p.name.startswith("0091-native-g27-")]
assert len(wheel) == 1, "Expected one numbered native wheel patch (0091)"
followup = [p for p in patches if p.name.startswith("0092-native-g27-")]
assert len(followup) == 1, "Expected one numbered wheel lifecycle patch (0092)"
assert not any(p.name[:4].isdigit() and int(p.name[:4]) > 92
               for p in patches), "Unexpected later patch in wheel-only branch"
for patch in patches:
    data = patch.read_bytes()
    if git("apply", "--check", "-", data=data, check=False).returncode:
        data = data.replace(b"\r\n", b"\n")
    result = git("apply", "--whitespace=nowarn", "-", data=data, check=False)
    if result.returncode:
        raise SystemExit(f"{patch.name}: {result.stderr.decode(errors='replace')}")
    print("PASS", patch.name)
