# extract_aud_tverb8320.py - cuts the socetverb leaf 0x8320 (GT6_AUDIO_AVX512_BEGIN/END block of
# spu_audio/gt6_socetverb_04c00/spu_recomp.c) into tools/tests/gen/aud_ref_tverb8320.c for test_aud_tverb8320.c.
# Exit target 0x8370 is supplied by the test (a recorder).
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
r = subprocess.call([sys.executable, "-I", os.path.join(here, "extract_aud_leaf.py"), "spu_audio/gt6_socetverb_04c00", "00008320",
                     os.path.join(here, "gen", "aud_ref_tverb8320.c")])
sys.exit(r)
