"""Regenerate the SDL2 forwarding export list from the supplied original DLL.

Uses binutils objdump. Only SDL_InitSubSystem is locally wrapped; every other
named export forwards to SDL2_orig.dll with its original ordinal.
"""
from __future__ import annotations

import re
import subprocess
import sys
from pathlib import Path


def main() -> None:
    if len(sys.argv) != 3:
        raise SystemExit("usage: generate_sdl_proxy_def.py SDL2-original.dll output.def")
    source = Path(sys.argv[1])
    destination = Path(sys.argv[2])
    output = subprocess.check_output(["objdump", "-p", str(source)], text=True)
    marker = "[Ordinal/Name Pointer] Table -- Ordinal Base"
    if marker not in output:
        raise SystemExit("no PE named export directory found")
    lines = output.split(marker, 1)[1].splitlines()
    items = []
    for line in lines:
        found = re.match(r"\s*\[\s*\d+\]\s+\+base\[\s*(\d+)\]\s+[0-9a-fA-F]+\s+(\S+)", line)
        if found:
            ordinal = int(found.group(1))
            name = found.group(2)
            if not re.fullmatch(r"[A-Za-z_][A-Za-z0-9_]*", name):
                raise SystemExit(f"unsafe PE export name: {name!r}")
            items.append((ordinal, name))
        elif items:
            break
    if len(items) != 0x34D:
        raise SystemExit(f"unexpected SDL2 export count: {len(items)} (expected 845)")
    if (357, "SDL_InitSubSystem") not in items:
        raise SystemExit("SDL_InitSubSystem must have ordinal 357")
    data = ["; Auto-generated from the tester's exact SDL2.dll; no code copied", "LIBRARY SDL2.dll", "EXPORTS"]
    for ordinal, name in items:
        if name == "SDL_InitSubSystem":
            data.append(f"    {name} @{ordinal}")
        else:
            data.append(f"    {name}=SDL2_orig.{name} @{ordinal}")
    destination.write_text("\n".join(data) + "\n", encoding="ascii")
    print(f"Generated {len(items)} exported names; one wrapper, {len(items)-1} forwarded")


if __name__ == "__main__":
    main()
