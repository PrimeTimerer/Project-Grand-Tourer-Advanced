# extract_aud_12dc0.py - cuts the socefilter leaf 0x12DC0 (GT6_AUDIO_AVX512_BEGIN/END block of
# spu_audio/gt6_socefilter_12c00/spu_recomp.c) into tools/tests/gen/aud_ref_12DC0.c for tools/tests/test_aud_12dc0.c.
# It is extract_aud_leaf.py with this leaf's defaults; the exit targets are 0x12D40 and 0x12E60 (the test supplies recorders).
import os, subprocess, sys
here = os.path.dirname(os.path.abspath(__file__))
out = os.path.join(here, "gen", "aud_ref_12DC0.c")
sys.exit(subprocess.call([sys.executable, "-I", os.path.join(here, "extract_aud_leaf.py"),
                          "spu_audio/gt6_socefilter_12c00", "00012DC0", out]))
