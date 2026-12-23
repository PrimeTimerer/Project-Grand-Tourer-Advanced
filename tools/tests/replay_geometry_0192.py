"""Check paired r26 geometry offline.

Each side has r26_hex (960 bytes of point-major BE floats, XYZ vectors of
four lanes), lane_mask, camera, and lanes keyed by active lane number.
Each lane supplies patch_id, owner, bounds, source_controls,
local_to_view (3x4 row-major affine),
vertex_samples (one index into its 20 evaluations per mesh vertex), and
mesh (the 0191 UV, XYZ, triangle and shared-edge fields). Owner records
identify the run, race, shot, camera, viewport, instance and generation.
Source controls carry format xyz_be_f32, count, raw_hex, and capture_id
plus source_generation. Bounds carry a view-space center_xyz and radius_m.
Sides identify full/reduced mode and require the same recorded perspective
camera, ownership and patch IDs. The lane
evidence may map a subset of evaluations to the final indexed mesh.
"""

import argparse
from copy import deepcopy
import json
import math
from pathlib import Path
import struct

import replay_geometry_0191 as geometry


IDENTITY_FIELDS = ("run_id", "race_id", "shot_id", "camera_id", "viewport_id",
                   "owner_id", "owner_generation", "instance_id")
PROTECTION_FIELDS = ("player", "b_spec", "camera_focus", "mirror", "replay", "pit", "unknown")


def token(value):
    return (type(value) is str and bool(value.strip())) or (type(value) is int and value > 0)


def decode_r26(encoded, mask):
    geometry.require(type(mask) is int and 0 < mask < 16, "invalid lane mask")
    geometry.require(type(encoded) is str and len(encoded) == 1920, "expected 960 r26 bytes")
    raw = bytes.fromhex(encoded)
    geometry.require(len(raw) == 960, "invalid r26 hex bytes")
    words = struct.unpack(">240f", raw)
    points = {}
    for lane in range(4):
        if mask & (1 << lane):
            xyz = [[words[k * 12 + axis * 4 + lane] for axis in range(3)] for k in range(20)]
            geometry.require(all(math.isfinite(x) for point in xyz for x in point),
                             "nonfinite active-lane evaluation")
            points[str(lane)] = geometry.vectors(xyz, 3)
    return points


def source_controls(record):
    source = record["source_controls"]
    count = source["count"]
    encoded = source["raw_hex"]
    geometry.require(source["format"] == "xyz_be_f32" and type(count) is int and count > 0 and
                     type(encoded) is str and len(encoded) == count * 24 and
                     token(source["capture_id"]) and token(source["source_generation"]),
                     "invalid source control format, count, or provenance")
    raw = bytes.fromhex(encoded)
    geometry.require(len(raw) == count * 12 and
                     all(math.isfinite(x) for point in struct.iter_unpack(">3f", raw) for x in point),
                     "invalid source control bytes")
    return raw, source["capture_id"], source["source_generation"]


def checked_mesh(record, points, camera):
    transform = geometry.vectors(record["local_to_view"], 4)
    geometry.require(len(transform) == 3, "expected three local-to-view rows")
    mesh = record["mesh"]
    view = geometry.vectors(mesh["xyz"], 3)
    indices = geometry.valid_indices(record["vertex_samples"], len(points))
    geometry.require(len(indices) == len(view) and len(set(indices)) == len(indices),
                     "incomplete or duplicate evaluation mapping")
    for sample, observed in zip(indices, view):
        local = (*points[sample], 1)
        expected = tuple(sum(a * b for a, b in zip(row, local)) for row in transform)
        geometry.require(expected == observed, "evaluation does not map to captured view XYZ")
    bounds = record["bounds"]
    center, = geometry.vectors([bounds["center_xyz"]], 3)
    radius_vec, = geometry.vectors([[bounds["radius_m"]]], 1)
    radius, = radius_vec
    depth = center[2] - radius
    geometry.require(radius > 0 and depth >= 80 and all(
        sum((x - c) ** 2 for x, c in zip(point, center)) <= radius ** 2 for point in view),
        "invalid bound, near vehicle, or mesh outside vehicle bound")
    focal = max(geometry.camera_values(camera)[:2])
    radial_upper = abs(center[0]) + abs(center[1]) + radius
    diameter_squared = (2 * radius * focal / depth) ** 2 * (1 + (radial_upper / depth) ** 2)
    geometry.require(diameter_squared <= 48 ** 2, "vehicle size bound exceeds 48 px")
    return geometry.parse_surface(mesh)


def verify(pair):
    full, reduced = pair["full"], pair["reduced"]
    geometry.require(full["mode"] == "full" and reduced["mode"] == "reduced",
                     "expected paired full and reduced captures")
    for side in (full, reduced):
        geometry.require(side["perspective"] is True and side["guard_verified"] is True and
                         side["zoom_or_transition"] is False, "unsupported view or missing guard")
    geometry.require(full["lane_mask"] == reduced["lane_mask"], "lane masks differ")
    full_points = decode_r26(full["r26_hex"], full["lane_mask"])
    reduced_points = decode_r26(reduced["r26_hex"], reduced["lane_mask"])
    geometry.require(set(full["lanes"]) == set(reduced["lanes"]) == set(full_points),
                     "lane records must match active mask")
    geometry.require(geometry.camera_values(full["camera"]) == geometry.camera_values(reduced["camera"]),
                     "camera projection differs")
    results = {}
    for lane in full_points:
        a, b = full["lanes"][lane], reduced["lanes"][lane]
        geometry.require(token(a["patch_id"]) and a["patch_id"] == b["patch_id"] and token(b["patch_id"]),
                         "patch identity differs or is missing")
        for record in (a, b):
            owner = record["owner"]
            geometry.require(owner["role"] == "ai" and owner["pass"] == "main" and
                             all(owner["protection"][flag] is False for flag in PROTECTION_FIELDS),
                             "protected or unsupported draw")
            geometry.require(all(token(owner[key]) for key in IDENTITY_FIELDS),
                             "incomplete ownership or view identity")
        geometry.require(a["owner"] == b["owner"], "ownership or view identity differs")
        geometry.require(a["local_to_view"] == b["local_to_view"], "local-to-view transform differs")
        geometry.require(source_controls(a) == source_controls(b), "source controls or provenance differ")
        geometry.require(a["bounds"] == b["bounds"], "vehicle bounds differ")
        results[lane] = geometry.verify_surfaces(
            checked_mesh(a, full_points[lane], full["camera"]),
            checked_mesh(b, reduced_points[lane], reduced["camera"]), full["camera"])
    return {"offline_verified": True, "lanes": results}


def synthetic_pair():
    positions = [(0, 0, 100), (1, 0, 100), (1, 1, 100), (0, 1, 100), (0.5, 0.5, 100)]
    indices = (0, 3, 7, 13, 19)
    samples = [(0, 0, 100)] * 20
    for index, position in zip(indices, positions):
        samples[index] = position
    raw = struct.pack(">240f", *(xyz[axis] + (lane if axis == 0 else 0)
                                for xyz in samples for axis in range(3) for lane in range(4)))
    side = {"r26_hex": raw.hex(), "lane_mask": 15, "lanes": {}, "mode": "full",
            "perspective": True, "guard_verified": True, "zoom_or_transition": False,
            "camera": {"focal_x_px": 100, "focal_y_px": 100, "near_m": 1}}
    for lane in range(4):
        side["lanes"][str(lane)] = {
            "patch_id": lane + 1,
            "owner": {**dict.fromkeys(IDENTITY_FIELDS, 1), "role": "ai", "pass": "main",
                      "protection": dict.fromkeys(PROTECTION_FIELDS, False)},
            "bounds": {"center_xyz": [lane, 0, 100], "radius_m": 2},
            "source_controls": {"format": "xyz_be_f32", "count": 4, "capture_id": lane + 1,
                                "source_generation": 1, "raw_hex": struct.pack(
                                    ">12f", *(axis for xyz in positions[:4] for axis in xyz)).hex()},
            "local_to_view": [[1, 0, 0, 0], [0, 1, 0, 0], [0, 0, 1, 0]],
            "vertex_samples": list(indices),
            "mesh": {
                "uv": [[0, 0], [1, 0], [1, 1], [0, 1], [0.5, 0.5]],
                "xyz": [[x + lane, y, z] for x, y, z in positions],
                "triangles": [[0, 1, 4], [1, 2, 4], [2, 3, 4], [3, 0, 4]],
                "shared_edges": {"bottom": [0, 1], "right": [1, 2], "top": [2, 3], "left": [3, 0]},
            },
        }
    return {"full": side, "reduced": {**deepcopy(side), "mode": "reduced"}}


def selftest():
    pair = synthetic_pair()
    reduced = deepcopy(pair)
    for record in reduced["reduced"]["lanes"].values():
        record["vertex_samples"].pop()
        record["mesh"]["xyz"].pop()
        record["mesh"]["uv"].pop()
        record["mesh"]["triangles"] = [[0, 1, 2], [0, 2, 3]]
    for case in (pair, reduced):
        result = verify(case)
        geometry.require(set(result["lanes"]) == {"0", "1", "2", "3"} and all(
            report["screen_error_upper_px_squared"] == "0" for report in result["lanes"].values()),
            "synthetic exact overlay failed")
    partial = deepcopy(pair)
    for side in partial.values():
        side["lane_mask"] = 9
        del side["lanes"]["1"], side["lanes"]["2"]
        raw = bytearray.fromhex(side["r26_hex"])
        struct.pack_into(">f", raw, 4, math.nan)
        side["r26_hex"] = raw.hex()
    geometry.require(set(verify(partial)["lanes"]) == {"0", "3"}, "partial mask witness failed")
    broken = []
    for path, value in (
        (("lane_mask",), 7),
        (("r26_hex",), pair["full"]["r26_hex"][:-2]),
        (("camera", "near_m"), 10),
        (("mode",), "full"),
        (("guard_verified",), False),
        (("zoom_or_transition",), True),
        (("lanes", "3", "owner", "protection", "mirror"), True),
        (("lanes", "2", "owner", "owner_generation"), 2),
        (("lanes", "1", "owner", "pass"), "reflection"),
        (("lanes", "0", "vertex_samples", 4), 15),
        (("lanes", "0", "source_controls", "raw_hex"), "00" * 48),
        (("lanes", "0", "source_controls", "source_generation"), 2),
        (("lanes", "0", "source_controls", "count"), 3),
        (("lanes", "0", "mesh", "triangles", 0), [0, 4, 1]),
        (("lanes", "0", "mesh", "shared_edges", "bottom"), [0, 4]),
    ):
        case = deepcopy(pair)
        target = case["reduced"]
        for key in path[:-1]:
            target = target[key]
        target[path[-1]] = value
        broken.append(case)
    missing = deepcopy(pair)
    del missing["reduced"]["lanes"]["3"]
    broken += [missing, {"full": pair["full"]}]
    near = deepcopy(pair)
    for side in near.values():
        side["camera"]["near_m"] = 100
    broken.append(near)
    for bounds in ({"center_xyz": [0, 0, 99], "radius_m": 20},
                   {"center_xyz": [0, 0, 105], "radius_m": 25}):
        case = deepcopy(pair)
        for side in case.values():
            side["lanes"]["0"]["bounds"] = bounds
        broken.append(case)
    displaced = deepcopy(pair)
    side = displaced["reduced"]
    raw = bytearray.fromhex(side["r26_hex"])
    struct.pack_into(">f", raw, 19 * 48, 1.0)
    side["r26_hex"] = raw.hex()
    side["lanes"]["0"]["mesh"]["xyz"][4][0] = 1.0
    broken.append(displaced)
    for case in broken:
        try:
            verify(case)
        except (ValueError, KeyError):
            continue
        raise ValueError("invalid synthetic pair was accepted")
    return {"accepted": 3, "rejected": len(broken)}


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--pair", type=Path)
    group.add_argument("--selftest", action="store_true")
    args = parser.parse_args()
    try:
        result = {"selftest": selftest()} if args.selftest else verify(geometry.read_json(args.pair))
    except (OSError, ValueError, TypeError, KeyError, OverflowError) as error:
        parser.exit(1, f"rejected: {error}\n")
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
