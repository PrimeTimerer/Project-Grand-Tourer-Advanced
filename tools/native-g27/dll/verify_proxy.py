"""Read-only PE structural check of a generated SDL2 forwarding proxy.

Static verification only, does not prove that Windows loader accepts the DLL.
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path


def inspect(path: Path):
    text = subprocess.check_output(["objdump", "-p", str(path)], text=True)
    exports = {}
    in_names = False
    for line in text.splitlines():
        if line.startswith("[Ordinal/Name Pointer] Table"):
            in_names = True
            continue
        if in_names:
            match = re.match(r"\s*\[\s*\d+\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)", line)
            if match:
                exports[match.group(2)] = int(match.group(1))
            elif exports:
                break
    imports = re.findall(r"DLL Name:\s*(\S+)", text)
    forwarders = re.findall(r"Forwarder RVA -- (\S+)", text)
    return exports, imports, forwarders, text


def main():
    original, built = [Path(x) for x in sys.argv[1:]]
    original_exports, _, _, _ = inspect(original)
    built_exports, imports, forwarders, details = inspect(built)
    assert len(original_exports) == 845
    assert built_exports == original_exports, "export names/ordinals differ"
    assert len(forwarders) == 844, f"unexpected number of forwarders: {len(forwarders)}"
    assert not any(f == "SDL2_orig.SDL_InitSubSystem" for f in forwarders)
    assert set(forwarders) == {f"SDL2_orig.{n}" for n in original_exports if n != "SDL_InitSubSystem"}
    assert set(imports) == {"KERNEL32.dll"}, f"unexpected dependencies: {imports}"
    assert "SDL_InitSubSystem" in details
    assert "DYNAMIC_BASE" in details and "NX_COMPAT" in details
    print("STATIC PASS: 845 exact export names/ordinals, 844 correct forwards, wrapper and imports")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        raise SystemExit("usage: verify_proxy.py ORIGINAL_SDL2.dll SDL2-proxy.dll")
    main()
