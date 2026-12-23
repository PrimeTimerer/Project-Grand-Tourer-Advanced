"""Check the SmoothMesh S data flow and classify owner capture records offline.

The arithmetic witnesses use exact division away from rounding thresholds.
They do not emulate SPU floating point or replay runtime triangle output.
"""

import argparse
from collections import Counter
import json
import math
from pathlib import Path
import struct


ROOT = Path(__file__).resolve().parents[2]
JOBS = ROOT / "spu_jobs"


def require(condition, message):
    if not condition:
        raise ValueError(message)


def ordered_source(source, label, *snippets):
    end = 0
    for snippet in snippets:
        start = source.find(snippet, end)
        require(start >= 0, f"{label}: missing ordered source anchor {snippet!r}")
        end = start + len(snippet)


def check_source():
    producer = (JOBS / "jobmod_44ed3fe39dae_e0030" / "spu_recomp.c").read_text(encoding="utf-8")
    consumer = (JOBS / "jobmod_9039b3cc346b_e0030" / "spu_recomp.c").read_text(encoding="utf-8")
    ordered_source(
        producer, "44ed producer ratio, table index and J.3C",
        "spu_frest(ctx->gpr[11])",
        "ctx->gpr[105] = spu_fi(ctx->gpr[11], ctx->gpr[21])",
        "ctx->gpr[8] = spu_fm(ctx->gpr[110], ctx->gpr[105])",
        "ctx->gpr[80] = spu_fnms(ctx->gpr[8], ctx->gpr[11], ctx->gpr[110])",
        "ctx->gpr[98] = spu_fma(ctx->gpr[80], ctx->gpr[105], ctx->gpr[8])",
        "ctx->gpr[99] = spu_ah(ctx->gpr[99], ctx->gpr[42])",
        "ctx->gpr[106] = spu_ilhu(0x3F00)",
        "ctx->gpr[98] = spu_fcgt(ctx->gpr[106], ctx->gpr[98])",
        "ctx->gpr[81] = spu_cwd(ctx->gpr[1], 12)",
        "ctx->gpr[22] = spu_selb(ctx->gpr[110], ctx->gpr[2], ctx->gpr[98])",
        "ctx->gpr[29] = spu_shufb(ctx->gpr[22], ctx->gpr[46], ctx->gpr[81])",
        "ctx->gpr[7] = spu_shufb(ctx->gpr[99], ctx->gpr[29], ctx->gpr[30])",
        "spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + 0x320, ctx->gpr[7])",
    )
    ordered_source(
        consumer, "9039 J.3C and M.1C into both tessellation paths",
        "ctx->gpr[91] = spu_ila(0x10203)",
        "ctx->gpr[82] = spu_ls_read128(ctx, ctx->gpr[85]._u32[0] + 0x30)",
        "ctx->gpr[23] = spu_rotqbyi(ctx->gpr[82], 12)",
        "ctx->gpr[16] = spu_shufb(ctx->gpr[23], ctx->gpr[23], ctx->gpr[91])",
        "spu_link(0x5BA4)",
        "void jobmod_9039b3cc346b_e0030_spu_func_00006FA0(spu_context* ctx) {",
        "spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + 0x290, ctx->gpr[16])",
        "ctx->gpr[59] = spu_ls_read128(ctx, ctx->gpr[105]._u32[0] + 0x10)",
        "ctx->gpr[30] = spu_rotqbyi(ctx->gpr[59], 12)",
        "spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + 0xD0, ctx->gpr[28])",
        "ctx->gpr[18] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0x290)",
        "spu_link(0x87A0)",
        "ctx->gpr[18] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0x290)",
        "spu_link(0x8838)",
    )
    ordered_source(
        consumer, "ECC8 triangle quotient and bins",
        "void jobmod_9039b3cc346b_e0030_spu_func_0000ECC8(spu_context* ctx) {",
        "ctx->gpr[113] = spu_ori(ctx->gpr[18], 0)",
        "ctx->gpr[20] = spu_frest(ctx->gpr[18])",
        "ctx->gpr[85] = spu_fi(ctx->gpr[18], ctx->gpr[20])",
        "ctx->gpr[39] = spu_fm(ctx->gpr[113], ctx->gpr[85])",
        "ctx->gpr[32] = spu_selb(ctx->gpr[39], ctx->gpr[105], ctx->gpr[40])",
        "ctx->gpr[53] = spu_cuflt(ctx->gpr[74], 123)",
        "ctx->gpr[26] = spu_fm(ctx->gpr[43], ctx->gpr[53])",
        "ctx->gpr[71] = spu_cfltu(ctx->gpr[3], 173)",
        "ctx->gpr[72] = spu_ceq(ctx->gpr[71], ctx->gpr[127])",
    )
    ordered_source(
        consumer, "FAE0 quad quotient and bins",
        "void jobmod_9039b3cc346b_e0030_spu_func_0000FAE0(spu_context* ctx) {",
        "spu_ls_write128(ctx, ctx->gpr[1]._u32[0] + 0x250, ctx->gpr[18])",
        "ctx->gpr[34] = spu_frest(ctx->gpr[33])",
        "ctx->gpr[20] = spu_fi(ctx->gpr[33], ctx->gpr[34])",
        "ctx->gpr[3] = spu_ls_read128(ctx, ctx->gpr[1]._u32[0] + 0x250)",
        "ctx->gpr[45] = spu_fm(ctx->gpr[3], ctx->gpr[20])",
        "ctx->gpr[33] = spu_selb(ctx->gpr[45], ctx->gpr[123], ctx->gpr[46])",
        "ctx->gpr[17] = spu_cuflt(ctx->gpr[9], 123)",
        "ctx->gpr[30] = spu_fm(ctx->gpr[56], ctx->gpr[17])",
        "ctx->gpr[77] = spu_cfltu(ctx->gpr[30], 173)",
        "ctx->gpr[2] = spu_ceq(ctx->gpr[77], ctx->gpr[4])",
    )


def check_witnesses():
    def producer_s(a, z):
        return 0.0 if a / z < 0.5 else a

    def edge_bin(s, d, cap, weight_byte):
        # Symmetric lanes leave the adjacent minimum unchanged.
        return int(min(7.0, max(0.0, min(s / d, cap) * weight_byte / 256)))

    require(producer_s(7.0, 16.0) == 0.0, "producer zero below q=0.5")
    require(producer_s(8.0, 16.0) == 8.0, "producer preserves A at q=0.5")
    require(edge_bin(0.0, 16.0, 12.0, 128) == 0, "zero flows to zero bin")
    require(edge_bin(16.0, 16.0, 12.0, 128) == 0, "nonzero S may still yield zero bin")
    require(edge_bin(88.0, 16.0, 12.0, 128) == 2, "S-dependent bin")
    require(edge_bin(88.0 * 0.8, 16.0, 12.0, 128) == 2, "bin may stay equal")
    require(edge_bin(68.0, 16.0, 12.0, 128) == 2, "unscaled bin above boundary")
    require(edge_bin(68.0 * 0.8, 16.0, 12.0, 128) == 1, "scale can change bin")
    require(edge_bin(80.0, 16.0, 2.0, 128) == 1, "independent M.1C cap")


def check_capture(directory):
    files = sorted(directory.glob("sample_*.json"))
    require(files, f"{directory}: no sample_*.json files")
    counts = Counter(zero=0, nonzero=0, nonfinite_or_negative=0, with_m=0, with_k=0, replayable=0)
    by_producer = {}
    for path in files:
        entry = json.loads(path.read_text(encoding="utf-8"))
        j_bytes = bytes.fromhex(entry["j_bytes_hex"])
        require(len(j_bytes) == 96, f"{path}: expected 96 J bytes")
        captured = int(entry["source_s_hex"], 16)
        require(captured == int.from_bytes(j_bytes[0x3C:0x40], "big"),
                f"{path}: source_s_hex disagrees with J+0x3C")
        s = struct.unpack_from(">f", j_bytes, 0x3C)[0]
        kind = "zero" if s == 0 else "nonzero"
        counts[kind] += 1
        by_producer.setdefault(entry["producer"], Counter())[kind] += 1
        if not math.isfinite(s) or s < 0:
            counts["nonfinite_or_negative"] += 1
        if entry.get("m_bytes_hex"):
            counts["with_m"] += 1
        if entry.get("k_bytes_hex"):
            counts["with_k"] += 1
        if entry.get("replayable"):
            counts["replayable"] += 1
    return {
        "samples": len(files),
        "counts": dict(counts),
        "by_producer": {key: dict(values) for key, values in by_producer.items()},
    }


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--owner-samples", type=Path, help="directory containing sample_*.json")
    args = parser.parse_args()
    try:
        check_source()
        check_witnesses()
        result = {"source_anchors": "passed", "arithmetic_witnesses": "passed"}
        if args.owner_samples is not None:
            result["capture"] = check_capture(args.owner_samples)
    except (OSError, ValueError, TypeError, KeyError) as error:
        parser.exit(1, f"{error}\n")
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
