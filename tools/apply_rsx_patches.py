"""Apply the full pinned renderer-only patch sequence in a fresh checkout."""
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
runtime = root / 'ps3recomp'
pin = '4e8f3ca87a3e1d87bb83b8b7e9348fe2685cd514'

def git(*args, data=None, check=True):
    return subprocess.run(['git', '-C', str(runtime), *args], input=data,
                          check=check, capture_output=True)

assert git('rev-parse', 'HEAD').stdout.decode().strip() == pin, 'Unexpected runtime pin'
assert not git('status', '--porcelain').stdout, 'Runtime already modified; use a clean checkout'
patches = sorted((root / 'patches').glob('*.patch'))
assert len(patches) == 134, f'Expected 134 patch files, found {len(patches)}'
assert not any('native-g27' in p.name for p in patches), 'Wheel patch must not be present'
for patch in patches:
    data = patch.read_bytes()
    if git('apply', '--check', '-', data=data, check=False).returncode:
        data = data.replace(b'\r\n', b'\n')
    result = git('apply', '--whitespace=nowarn', '-', data=data, check=False)
    if result.returncode:
        raise SystemExit(f'{patch.name}: {result.stderr.decode(errors="replace")}')
    print('PASS', patch.name)
