"""Verify actual GT6 exposure patch writes/restores in a mock guest VM."""
import argparse
import os
from pathlib import Path
import shutil
import subprocess


ROOT = Path(__file__).resolve().parents[2]
if (ROOT / "src/gt6_host.cpp").is_file():
    ROOT = ROOT / "src"
FIXTURE_HEAD = r"""
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

static std::vector<unsigned char> guest;
static unsigned base, writes;
static int real_res, smoke, glare, cave_calls;
static const char* exposure_env;
static const char* scale_env;

static void require(bool ok, const char* text)
{
    if (ok) return;
    std::fprintf(stderr, "FAIL: %s\n", text);
    std::exit(1);
}

static unsigned char vm_read8(unsigned addr)
{
    require(addr >= base && addr - base < guest.size(), "guest read in fixture");
    return guest[addr - base];
}

static void vm_write8(unsigned addr, unsigned char value)
{
    require(addr >= base && addr - base < guest.size(), "guest write in fixture");
    guest[addr - base] = value;
    ++writes;
}

extern "C" int gt6_real_res(void) { return real_res; }
extern "C" void gt6_patch_caves_init(void)
{
    ++cave_calls;
    smoke = 9;
    glare = 13;
}

static const char* fixture_getenv(const char* name)
{
    if (std::strcmp(name, "GT6_PATCH_EXPOSURE_SCALE_FIX") == 0) return exposure_env;
    if (std::strcmp(name, "GT6_PATCH_SCALE_FIXES") == 0) return scale_env;
    return nullptr;
}

#define getenv fixture_getenv
"""

FIXTURE_TAIL = r"""
#undef getenv

int main(int argc, char** argv)
{
    require(argc == 5, "usage: fixture exposure-env scale-env real-res expected");
    exposure_env = argv[1][0] == '-' ? nullptr : argv[1];
    scale_env = argv[2][0] == '-' ? nullptr : argv[2];
    real_res = std::atoi(argv[3]);
    const int expected = std::atoi(argv[4]);

    unsigned lo = ~0u, hi = 0, byte_count = 0;
    for (const auto& d : k_gt6_patch_data) {
        if (d.guard != &g_gt6p_exposure_scale_fix) continue;
        require(d.len == 4 && d.addr <= ~0u - d.len - 1, "four-byte table entry");
        lo = std::min(lo, d.addr);
        hi = std::max(hi, d.addr + d.len);
        byte_count += d.len;
    }
    require(byte_count == 2896 && hi > lo && lo > 0, "724 exposure words");
    base = lo - 1;
    guest.resize(hi - base + 1);
    for (unsigned i = 0; i < guest.size(); ++i)
        guest[i] = static_cast<unsigned char>((i * 37u) ^ (i >> 8) ^ 0xA5u);
    const auto original = guest;
    auto patched = original;
    auto seen = original;
    std::fill(seen.begin(), seen.end(), 0);
    for (const auto& d : k_gt6_patch_data) {
        if (d.guard != &g_gt6p_exposure_scale_fix) continue;
        for (unsigned k = 0; k < d.len; ++k) {
            const unsigned index = d.addr + k - base;
            require(!seen[index], "no table byte written twice");
            seen[index] = 1;
            patched[index] = d.bytes[k];
        }
    }
    require(patched != original, "fixture distinguishes original and patched bytes");
    gt6_patches_init();
    require(cave_calls == 1 && smoke == 9 && glare == 13, "cave fixture initialized");
    require(gt6_patch_exposure_fix_get() == expected && s_exp_orig_n == byte_count,
            "startup exposure state and exact snapshot length");
    require(guest == (expected ? patched : original), "startup bytes and neighbours");
    require(writes == (expected ? byte_count : 0u), "startup write count");

    for (const int next : {0, 0, 1, 1, 0, 1, 0}) {
        const int previous = gt6_patch_exposure_fix_get();
        const unsigned before = writes;
        gt6_patch_exposure_fix_set(next);
        require(gt6_patch_exposure_fix_get() == next, "toggle state");
        require(guest == (next ? patched : original), "toggle bytes and neighbours");
        require(writes - before == (next != previous ? byte_count : 0u), "toggle write count");
        require(cave_calls == 1 && smoke == 9 && glare == 13, "independent cave state");
    }
    return 0;
}
"""


def host_routines() -> str:
    source = (ROOT / "gt6_host.cpp").read_text(encoding="utf-8")
    begin = '#include "gt6_patches.inc"'
    end = "/* ---------------------------------------------------------------------------\n * [GT6 0143]"
    if source.count(begin) != 1 or source.count(end) != 1:
        raise RuntimeError("exposure source anchors changed")
    body = source.split(begin, 1)[1].split(end, 1)[0]
    for routine in ("gt6_patches_init", "gt6_patch_exposure_fix_get", "gt6_patch_exposure_fix_set"):
        if routine + "(" not in body:
            raise RuntimeError("missing exposure routine: " + routine)
    return begin + body


def main() -> None:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("out", type=Path, help="fresh directory for generated source and executable")
    args = parser.parse_args()
    out = args.out.resolve()
    compiler = shutil.which("clang-cl")
    if not compiler or out.exists():
        parser.error("requires clang-cl in an x64 VS shell and an unused output directory")
    source = FIXTURE_HEAD + host_routines() + FIXTURE_TAIL
    out.mkdir(parents=True, exist_ok=False)
    cpp = out / "exposure_fixture.cpp"
    exe = out / "exposure_fixture.exe"
    cpp.write_text(source, encoding="utf-8", newline="\n")
    env = {**os.environ, "TEMP": str(out), "TMP": str(out)}
    subprocess.run(
        [compiler, "/nologo", "/std:c++17", "/O2", "/W4", "/WX", "/D_CRT_SECURE_NO_WARNINGS",
         "/I" + str(ROOT), "/Fo:" + str(out / "exposure_fixture.obj"),
         "/Fe:" + str(exe), str(cpp), "/link", "/WX", "/incremental:no"],
        cwd=out, env=env, check=True, timeout=120,
    )
    cases = (
        ("explicit-on-unscaled", "1", "-", "0", "1"),
        ("explicit-on-common-off", "1", "0", "1", "1"),
        ("explicit-off-scaled", "0", "-", "1", "0"),
        ("default-unscaled", "-", "-", "0", "0"),
        ("default-1080p", "-", "-", "1", "1"),
        ("default-1440p", "-", "-", "2", "1"),
        ("default-4k", "-", "-", "3", "1"),
        ("common-off-scaled", "-", "0", "3", "0"),
    )
    for name, *case in cases:
        subprocess.run([str(exe), *case], cwd=out, env=env, check=True, timeout=15)
        print(f"PASS {name}", flush=True)


if __name__ == "__main__":
    main()
