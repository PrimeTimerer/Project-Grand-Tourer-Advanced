"""Verify paired view-space triangle meshes by exact UV triangulation overlay.

Input keys: full, reduced, camera. Each mesh has control_points (16 finite XYZ
vectors), uv (unique UV pairs), xyz (view-space XYZ by UV index), triangles
(three indices each) and shared_edges (named index sequences partitioning the
mesh boundary). Camera has focal_x_px, focal_y_px and near_m. Camera center is
irrelevant because it cancels when comparing corresponding projected points.
"""

import argparse
from collections import Counter
from fractions import Fraction
import json
from pathlib import Path


LIMIT_PX = Fraction(1, 4)


def require(condition, message):
    if not condition:
        raise ValueError(message)


def vectors(values, width):
    require(isinstance(values, list) and values, "missing vector array")
    result = []
    for value in values:
        require(isinstance(value, list) and len(value) == width, "wrong vector width")
        require(all(type(x) in (int, float, Fraction) for x in value), "non-numeric vector")
        result.append(tuple(Fraction(x) for x in value))
    return result


def orient(a, b, c):
    return (b[0] - a[0]) * (c[1] - a[1]) - (b[1] - a[1]) * (c[0] - a[0])


def valid_indices(values, size):
    require(isinstance(values, list) and all(type(x) is int and 0 <= x < size for x in values),
            "invalid mesh indices")
    return values


def check_uv_interiors(triangles):
    # Sweep U extents before exact separating-edge tests on candidates.
    active = []
    for left, right, bottom, top, current in sorted(triangles):
        active = [entry for entry in active if entry[0] >= left]
        for _, other_bottom, other_top, other in active:
            if other_top < bottom or top < other_bottom:
                continue
            for triangle, opposing in ((current, other), (other, current)):
                for a, b in zip(triangle, triangle[1:] + triangle[:1]):
                    for point in opposing:
                        in_edge = (
                            point != a and point != b and orient(a, b, point) == 0 and
                            all(min(x, y) <= p <= max(x, y) for x, y, p in zip(a, b, point))
                        )
                        require(not in_edge, "nonconforming UV edge")
            separated = any(
                all(orient(a, b, point) <= 0 for point in opposing)
                for triangle, opposing in ((current, other), (other, current))
                for a, b in zip(triangle, triangle[1:] + triangle[:1])
            )
            require(separated, "overlapping UV triangle interiors")
        active.append((right, bottom, top, current))


def parse_mesh(mesh):
    controls = vectors(mesh["control_points"], 3)
    require(len(controls) == 16, "expected 16 control points")
    return controls, *parse_surface(mesh)


def parse_surface(mesh):
    uv = vectors(mesh["uv"], 2)
    xyz = vectors(mesh["xyz"], 3)
    require(len(uv) == len(xyz) and len(set(uv)) == len(uv), "incomplete or duplicate UV mapping")
    faces = set()
    uv_bounds = []
    used = set()
    directed = Counter()
    require(isinstance(mesh["triangles"], list) and mesh["triangles"], "missing triangles")
    for face in mesh["triangles"]:
        members = valid_indices(face, len(uv))
        require(len(members) == 3, "invalid triangle")
        used.update(members)
        a, b, c = (uv[index] for index in members)
        require(orient(a, b, c) > 0, "non-positive UV triangle")
        key = tuple(sorted((a, b, c)))
        require(key not in faces, "duplicate triangle")
        faces.add(key)
        u, v = zip(a, b, c)
        uv_bounds.append((min(u), max(u), min(v), max(v), (a, b, c)))
        directed.update(((a, b), (b, c), (c, a)))

    check_uv_interiors(uv_bounds)
    require(len(used) == len(uv), "unused vertices")
    require(all(count == 1 for count in directed.values()), "nonmanifold or overlapping oriented edges")
    boundary = {tuple(sorted((a, b))) for a, b in directed if (b, a) not in directed}
    require(boundary, "missing boundary")
    claimed = set()
    seams = {}
    require(isinstance(mesh["shared_edges"], dict) and mesh["shared_edges"], "missing shared edges")
    for name, sequence in mesh["shared_edges"].items():
        indices = valid_indices(sequence, len(uv))
        require(len(indices) >= 2 and len(set(indices)) == len(indices), "invalid shared edge sequence")
        seams[name] = tuple((uv[i], xyz[i]) for i in indices)
        for a, b in zip(indices, indices[1:]):
            key = tuple(sorted((uv[a], uv[b])))
            require(key in boundary and key not in claimed, "duplicate or non-boundary shared edge")
            claimed.add(key)
    require(claimed == boundary, "incomplete indexed boundary")
    return [bounds[-1] for bounds in uv_bounds], dict(zip(uv, xyz)), seams


def camera_values(camera):
    values = [camera[key] for key in ("focal_x_px", "focal_y_px", "near_m")]
    result, = vectors([values], 3)
    require(all(value > 0 for value in result), "invalid camera")
    return result


def polygon_double_area(polygon):
    return sum(a[0] * b[1] - a[1] * b[0]
               for a, b in zip(polygon, polygon[1:] + polygon[:1]))


def intersection(full, reduced):
    polygon = list(full)
    for a, b in zip(reduced, reduced[1:] + reduced[:1]):
        clipped = []
        for p, q in zip(polygon, polygon[1:] + polygon[:1]):
            dp, dq = orient(a, b, p), orient(a, b, q)
            if dp >= 0:
                clipped.append(p)
            if dp * dq < 0:
                t = dp / (dp - dq)
                clipped.append(tuple(x + t * (y - x) for x, y in zip(p, q)))
        polygon = clipped
    return polygon


def overlay_cells(full_faces, reduced_faces):
    full_area = sum(polygon_double_area(face) for face in full_faces)
    reduced_area = sum(polygon_double_area(face) for face in reduced_faces)
    require(full_area == reduced_area, "UV domain area differs")
    identical = {tuple(sorted(face)): face for face in reduced_faces}
    if len(full_faces) == len(reduced_faces) and all(
            tuple(sorted(face)) in identical for face in full_faces):
        for face in full_faces:
            yield face, identical[tuple(sorted(face))], face
        return
    area = 0
    for full in full_faces:
        fu, fv = zip(*full)
        for reduced in reduced_faces:
            ru, rv = zip(*reduced)
            if (max(fu) <= min(ru) or max(ru) <= min(fu) or
                    max(fv) <= min(rv) or max(rv) <= min(fv)):
                continue
            polygon = intersection(full, reduced)
            cell_area = polygon_double_area(polygon)
            if cell_area > 0:
                area += cell_area
                yield full, reduced, polygon
    require(area == full_area, "incomplete UV domain overlay")


def sample_triangle(triangle, xyz, point):
    a, b, c = triangle
    area = orient(a, b, c)
    weights = (orient(b, c, point) / area, orient(c, a, point) / area, orient(a, b, point) / area)
    return tuple(sum(weight * xyz[v][axis] for weight, v in zip(weights, triangle))
                 for axis in range(3))


def verify(pair):
    full_control, full_faces, full_xyz, full_seams = parse_mesh(pair["full"])
    reduced_control, reduced_faces, reduced_xyz, reduced_seams = parse_mesh(pair["reduced"])
    require(full_control == reduced_control, "control points differ")
    return verify_surfaces((full_faces, full_xyz, full_seams),
                           (reduced_faces, reduced_xyz, reduced_seams), pair["camera"])


def verify_surfaces(full, reduced, camera):
    full_faces, full_xyz, full_seams = full
    reduced_faces, reduced_xyz, reduced_seams = reduced
    require(full_seams == reduced_seams, "indexed shared edge UVs or positions differ")
    fx, fy, near = camera_values(camera)
    require(all(point[2] > near for mesh in (full_xyz, reduced_xyz) for point in mesh.values()),
            "vertex at or behind near plane")
    bound_squared = Fraction()
    cell_count = 0
    for full_face, reduced_face, polygon in overlay_cells(full_faces, reduced_faces):
        cell_count += 1
        full = [sample_triangle(full_face, full_xyz, vertex) for vertex in polygon]
        reduced = [sample_triangle(reduced_face, reduced_xyz, vertex) for vertex in polygon]
        z_min = min(point[2] for point in full)
        reduced_z_min = min(point[2] for point in reduced)
        dz = max(abs(a[2] - b[2]) for a, b in zip(full, reduced))
        # For common barycentric coordinates, the maximum absolute value of
        # each affine numerator is bounded by its largest vertex magnitude.
        # x'/z' - x/z = (x' - x)/z' - x(z' - z)/(zz'), and likewise for y.
        squared = Fraction()
        for axis, focal in enumerate((fx, fy)):
            displacement = max(abs(a[axis] - b[axis]) for a, b in zip(full, reduced))
            extent = max(abs(point[axis]) for point in full)
            axis_bound = focal * (displacement + extent * dz / z_min) / reduced_z_min
            squared += axis_bound ** 2
        bound_squared = max(bound_squared, squared)
    require(bound_squared <= LIMIT_PX ** 2, "screen error bound exceeds 0.25 px")
    return {"verified": True, "full_triangles": len(full_faces),
            "reduced_triangles": len(reduced_faces), "overlay_cells": cell_count,
            "screen_error_upper_px_squared": str(bound_squared)}


def has_paired_geometry(sample):
    return isinstance(sample, dict) and {"full", "reduced", "camera"}.issubset(sample)


def check_owner_samples(directory):
    files = sorted(directory.glob("sample_*.json"))
    require(files, "no owner sample files")
    counts = Counter(samples=len(files), certified=0, missing_paired_geometry=0, rejected=0)
    for file in files:
        sample = read_json(file)
        if not has_paired_geometry(sample):
            counts["missing_paired_geometry"] += 1
            continue
        try:
            verify(sample)
        except (ValueError, KeyError, TypeError, OverflowError):
            counts["rejected"] += 1
        else:
            counts["certified"] += 1
    return counts


def read_json(path):
    def reject_nonfinite(value):
        raise ValueError(f"nonfinite value {value}")

    return json.loads(path.read_text(encoding="utf-8"), parse_float=Fraction,
                      parse_constant=reject_nonfinite)


def selftest():
    from copy import deepcopy

    full = {
        "control_points": [[0, 0, 10]] * 16,
        "uv": [[0, 0], [1, 0], [1, 1], [0, 1], [Fraction(1, 2), Fraction(1, 2)]],
        "xyz": [[0, 0, 10], [1, 0, 10], [1, 1, 10], [0, 1, 10], [0, 0, 10]],
        "triangles": [[0, 1, 4], [1, 2, 4], [2, 3, 4], [3, 0, 4]],
        "shared_edges": {"bottom": [0, 1], "right": [1, 2], "top": [2, 3], "left": [3, 0]},
    }
    pair = {"full": full, "reduced": deepcopy(full),
            "camera": {"focal_x_px": 10, "focal_y_px": 10, "near_m": 1}}
    pair["reduced"]["xyz"][4][0] = Fraction(1, 4)
    require(verify(pair)["screen_error_upper_px_squared"] == "1/16", "limit witness")
    overlay = deepcopy(pair)
    overlay["full"]["xyz"][4] = [Fraction(1, 2), Fraction(1, 2), 10]
    overlay["reduced"]["uv"].pop()
    overlay["reduced"]["xyz"].pop()
    overlay["reduced"]["triangles"] = [[0, 1, 2], [0, 2, 3]]
    require(verify(overlay)["screen_error_upper_px_squared"] == "0", "4-to-2 exact overlay witness")
    require(check_owner_shape_examples() == (2, 0), "owner records lack paired geometry")
    broken = []
    for path, value in (
        (("xyz", 4, 0), Fraction(251, 1000)),
        (("xyz", 4, 0), float("inf")),
        (("xyz", 4, 2), 1),
        (("xyz", 1, 0), 2),
        (("triangles", 0), [0, 2, 4]),
        (("shared_edges", "bottom"), [0, 4]),
    ):
        case = deepcopy(pair)
        target = case["reduced"]
        for key in path[:-1]:
            target = target[key]
        target[path[-1]] = value
        broken.append(case)
    incomplete = deepcopy(pair)
    del incomplete["reduced"]["shared_edges"]["bottom"]
    broken.append(incomplete)
    for case in broken:
        try:
            verify(case)
        except (ValueError, OverflowError):
            continue
        raise ValueError("invalid synthetic pair was accepted")
    return {"accepted": 2, "rejected": len(broken)}


def check_owner_shape_examples():
    samples = (
        {"source_s_hex": "0x00000000", "j_bytes_hex": "00" * 96, "replayable": False},
        {"control_points_xyz": [[0, 0, 10]] * 16, "original_bin": 7, "replayable": True},
    )
    paired = sum(has_paired_geometry(sample) for sample in samples)
    return len(samples) - paired, paired


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    group = parser.add_mutually_exclusive_group(required=True)
    group.add_argument("--selftest", action="store_true")
    group.add_argument("--owner-samples", type=Path)
    group.add_argument("--pair", type=Path)
    args = parser.parse_args()
    try:
        if args.selftest:
            result = {"selftest": selftest()}
        elif args.owner_samples:
            result = {"owner_samples": check_owner_samples(args.owner_samples)}
        else:
            result = verify(read_json(args.pair))
    except (OSError, ValueError, TypeError, KeyError, OverflowError) as error:
        parser.exit(1, f"uncertified: {error}\n")
    print(json.dumps(result, sort_keys=True))


if __name__ == "__main__":
    main()
