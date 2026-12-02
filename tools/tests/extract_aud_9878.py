# extract_aud_9878.py - cuts the socisynth leaf 0x9878 (GT6_AUDIO_AVX512_BEGIN/END block of
# spu_audio/gt6_socisynth_04c00/spu_recomp.c) into tools/tests/gen/aud_ref_9878.c for tools/tests/test_aud_9878.c.
# It is extract_aud_leaf.py with this leaf's defaults; the only exit target is 0x9918 (the test supplies a recorder).
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, "gen", "aud_ref_9878.c")
sys.exit(subprocess.call([sys.executable, "-I", os.path.join(here, "extract_aud_leaf.py"),
                          "spu_audio/gt6_socisynth_04c00", "00009878", out]))
