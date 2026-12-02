"""Audit the actual native driver fit and skinned suit over a complete steering turn.

From the repository root:
    python scripts/audit-driver-anatomy.py --model artemis --output artemis-audit.json --penetration --grasp

Requires Blender 4.5, CMake and a C++17 compiler. --sampler accepts a prebuilt
driver-anatomy-sample executable. --drivers can point at a staged candidate.
The default samples mesh contact every 3 degrees and motion every 0.75 degree.
For the densest collision sweep pass --collision-step 0.75.
--grasp uses the matching cook's checks.json and the vendor handle geometry.
"""

import argparse
import hashlib
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def arguments(argv):
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--model", required=True, choices=("artemis", "x29-plus"))
    parser.add_argument("--drivers", type=Path, default=ROOT / "assets/drivers")
    parser.add_argument("--wheels", type=Path, default=ROOT / "assets/wheels")
    parser.add_argument("--output", type=Path, required=True)
    parser.add_argument("--collision-step", type=float, choices=(0.75, 1.5, 3.0), default=3.0)
    parser.add_argument(
        "--penetration",
        action="store_true",
        help="Measure depth inside the central torso and opposing limbs at each surface contact.",
    )
    parser.add_argument(
        "--grasp",
        action="store_true",
        help="Check held hands against the two vendor CAD handle meshes at authored poses.",
    )
    parser.add_argument(
        "--joints",
        action="store_true",
        help="Measure sleeve mesh strain and elbow hinge-frame agreement at all native poses.",
    )
    parser.add_argument(
        "--fit",
        nargs=4,
        type=float,
        metavar=("SEAT_HEIGHT_M", "SEAT_DISTANCE_M", "SHOULDER_FACTOR", "TORSO_LEAN_DEG"),
        help="Sample an adjusted driver calibration at the authored wheel width. The JSON records the fit accepted by the native solver.",
    )
    parser.add_argument("--sampler", type=Path)
    parser.add_argument("--blender", type=Path)
    return parser.parse_args(argv)


def sampler_executable(folder):
    source = (ROOT / "scripts/driver-anatomy-sample.cpp").as_posix()
    (folder / "CMakeLists.txt").write_text(
        "cmake_minimum_required(VERSION 3.16)\nproject(DriverAudit LANGUAGES CXX)\n"
        f'add_executable(driver-anatomy-sample "{source}")\n'
        "target_compile_features(driver-anatomy-sample PRIVATE cxx_std_17)\n",
        encoding="utf-8",
    )
    build = folder / "build"
    subprocess.run(["cmake", "-S", folder, "-B", build, "-DCMAKE_BUILD_TYPE=Release"], check=True)
    subprocess.run(["cmake", "--build", build, "--config", "Release"], check=True)
    return next(
        path
        for path in build.rglob("driver-anatomy-sample*")
        if path.is_file() and path.name in ("driver-anatomy-sample", "driver-anatomy-sample.exe")
    )


def launch(args, argv):
    blender = (
        args.blender
        or shutil.which("blender")
        or next((ROOT / ".cache/blender").glob("blender-*/blender.exe"), None)
    )
    if not blender:
        raise SystemExit("Supply the path to Blender 4.5 with --blender.")
    with tempfile.TemporaryDirectory(prefix="driver-anatomy-") as name:
        folder = Path(name)
        binary = folder / "sample.bin"
        sampler = args.sampler or sampler_executable(folder)
        subprocess.run(
            [
                sampler,
                args.drivers / f"{args.model}.agd",
                binary,
                *(str(value) for value in (args.fit or [])),
            ],
            check=True,
        )
        subprocess.run(
            [
                blender,
                "--background",
                "--factory-startup",
                "--python-exit-code",
                "1",
                "--python",
                __file__,
                "--",
                binary,
                *argv,
            ],
            check=True,
        )


def audit(args, samples_path):
    import numpy as np
    from mathutils.bvhtree import BVHTree

    path = args.drivers / f"{args.model}.agd"
    source = path.read_bytes()
    version, nv, ni, nj, nf, _, _ = struct.unpack_from("<7I", source, 8)
    if source[:8] != b"AGDRVR1\0" or version not in (5, 6) or nf != 241:
        raise ValueError("Expected a v5 or v6 driver with 241 authored poses.")
    vertex_type = np.dtype([("values", "<f4", (9,)), ("joints", "<u4", (4,)), ("weights", "<f4", (4,))])
    vertices = np.frombuffer(source, vertex_type, nv, 36)
    indices = np.frombuffer(source, "<u4", ni, 36 + 68 * nv).reshape(-1, 3)
    offset = 36 + 68 * nv + 4 * ni
    palette = np.frombuffer(source, "<f4", nf * nj * 12, offset).reshape(nf, nj, 3, 4)
    offset += nf * nj * 48 + nf * 96
    width = float(np.frombuffer(source, "<f4", 8, offset)[0])
    roles = np.frombuffer(source, "<u4", nj, offset + 32)
    frames = np.frombuffer(source, "<f4", nf * 42, offset + 32 + nj * 4).reshape(nf, 2, 7, 3) * width
    pose_bytes = samples_path.read_bytes()
    applied_fit = None
    if pose_bytes[:8] in (b"AGDPOSE1", b"AGDPOSE2"):
        pose_count, role_count = struct.unpack_from("<II", pose_bytes, 8)
        if pose_count != 961 or role_count not in (15, 17):
            raise ValueError("Unsupported native pose sampler output.")
        pose_offset = 16
        if pose_bytes[:8] == b"AGDPOSE2":
            applied_fit = struct.unpack_from("<8f", pose_bytes, pose_offset)
            pose_offset += 32
    else:
        # Original offline samplers wrote 15 matrices and six XYZ landmarks without a header.
        pose_count, role_count, pose_offset = 961, 15, 0
    if roles.max() >= role_count:
        raise ValueError("The native sampler must be rebuilt to include the asset's fit roles.")
    matrix_values = role_count * 12
    raw = np.frombuffer(pose_bytes, "<f4", offset=pose_offset).reshape(pose_count, matrix_values + 18)
    role_matrices = raw[:, :matrix_values].reshape(pose_count, role_count, 3, 4)
    skeleton = raw[:, matrix_values:].reshape(pose_count, 2, 3, 3)
    part = vertices["values"][:, 8]
    joints, weights = vertices["joints"], vertices["weights"]
    dominant = roles[joints[np.arange(nv), weights.argmax(axis=1)]]
    for side in (0, 1):
        seam = dominant == 15 + side
        dominant[seam] = np.where(vertices["values"][seam, 7] <= 0.5374, 3 + side, 5 + side)
    rest = np.column_stack((vertices["values"][:, :3], np.ones(nv, dtype=np.float32)))
    angles = np.arange(-360, 360.01, 0.75)

    def skin(k, selected):
        a = k // 4
        fraction = (k % 4) * 0.25
        pose = (1 - fraction) * palette[a] + fraction * palette[min(a + 1, nf - 1)]
        transform = role_matrices[k, roles]
        skinned = transform[:, :, :3] @ (pose * width)
        skinned[:, :, 3] += transform[:, :, 3]
        used = joints[selected]
        xyz = np.zeros((len(used), 3), dtype=np.float32)
        for influence in range(4):
            xyz += (
                np.einsum("nij,nj->ni", skinned[used[:, influence]], rest[selected])
                * weights[selected, influence, None]
            )
        return xyz

    def unit(vec):
        return vec / np.maximum(np.linalg.norm(vec, axis=-1, keepdims=True), 1e-9)

    def region(triangles):
        ids, inverse = np.unique(triangles, return_inverse=True)
        if not len(ids):
            raise ValueError("An anatomical region has no source triangles.")
        return ids, inverse.reshape(-1, 3).tolist()

    neutral = skin(480, slice(None))
    shoulder_mid = skeleton[480, :, 0].mean(0)
    torso = indices[np.all(part[indices] == 2, axis=1)]
    center = neutral[torso].mean(axis=1)
    core = (abs(center[:, 0] - shoulder_mid[0]) < 0.115) & (center[:, 1] < shoulder_mid[1] - 0.035)
    regions = {"central_torso": region(torso[core])}
    palm_ids, palm_basis = [], []
    for side in range(2):
        label = str(side)
        glove = indices[np.all((part[indices] == 0) & (dominant[indices] == 1 + side), axis=1)]
        upper = indices[np.all((part[indices] == 1) & (dominant[indices] == 3 + side), axis=1)]
        forearm = indices[
            np.all((part[indices] == 1) & np.isin(dominant[indices], (5 + side, 7 + side)), axis=1)
        ]
        regions["glove" + label] = region(glove)
        regions["upper" + label] = region(upper)
        regions["forearm" + label] = region(forearm)
        sh, el, wr = skeleton[480, side]
        along_upper = (neutral[upper].mean(1) - sh) @ (el - sh) / np.dot(el - sh, el - sh)
        regions["distal_upper" + label] = region(upper[along_upper > 0.30])
        glove_ids = regions["glove" + label][0]
        displacement = neutral[glove_ids] - wr
        axis = unit(displacement.mean(0))
        along = displacement @ axis
        radius = np.linalg.norm(displacement - along[:, None] * axis, axis=1)
        ids = glove_ids[(along > 0.043) & (along < 0.077) & (radius < 0.039)]
        if len(ids) < 12:
            raise ValueError("Insufficient metacarpal surface samples.")
        palm_ids.append(ids)
        center = neutral[ids].mean(0)
        forward = unit(center - wr)
        cloud = neutral[ids] - center
        _, _, basis = np.linalg.svd(cloud - (cloud @ forward)[:, None] * forward, full_matrices=False)
        lateral = unit(basis[0])
        palm_basis.append((forward, lateral, unit(np.cross(forward, lateral))))

    def joint_metrics():
        # The original sleeve is a ring mesh. Its V coordinate runs from the
        # shoulder to the cuff, and U runs around a complete cloth ring.
        sleeve = part == 1
        faces = indices[np.all(sleeve[indices], axis=1)]
        edges = np.unique(
            np.sort(np.concatenate((faces[:, [0, 1]], faces[:, [1, 2]], faces[:, [2, 0]])), axis=1), axis=0
        )
        uv = vertices["values"][:, 6:8]
        neutral_hinge = unit(
            np.cross(skeleton[480, :, 1] - skeleton[480, :, 0], skeleton[480, :, 2] - skeleton[480, :, 1])
        )
        neutral_matrices = role_matrices[480, roles, :, :3] @ (palette[120, :, :, :3] * width)

        def section_area(points):
            radial = points - points.mean(axis=0)
            return 0.5 * np.linalg.norm(np.cross(radial, np.roll(radial, -1, axis=0)).sum(axis=0))

        def extremum(data, column, maximum=False):
            index = np.argmax(data[:, column]) if maximum else np.argmin(data[:, column])
            return {"value": round(float(data[index, column]), 4), "steering_deg": float(angles[index])}

        def check_fold(side, name, bands):
            side_faces = faces[np.all(np.isin(dominant[faces], (3 + side, 5 + side, 7 + side)), axis=1)]
            across = uv[side_faces, 1]
            regions = [
                region(side_faces[np.all((across >= low) & (across <= high), axis=1)]) for low, high in bands
            ]
            side_indices, side_triangles = region(side_faces)
            least_cover = {"outward_margin_mm": float("inf"), "steering_deg": None}
            outside_count = 0
            contact_count = 0
            worst = {"max_mm": 0.0, "p95_mm_at_peak": 0.0, "steering_deg": None}
            stride = round(args.collision_step / 0.75)
            for k in range(0, len(angles), stride):
                if name == "elbow":
                    surface = BVHTree.FromPolygons(
                        skin(k, side_indices).tolist(), side_triangles, all_triangles=True
                    )
                    shoulder, elbow, wrist = skeleton[k, side]
                    outward = unit(unit(elbow - shoulder) - unit(wrist - elbow))
                    if np.linalg.norm(outward) < 0.5:
                        raise ValueError("Elbow coverage is undefined at a straight elbow.")
                    boundary, _, _, _ = surface.ray_cast(elbow + 0.30 * outward, -outward)
                    if boundary is None:
                        raise ValueError("Elbow ray missed the sleeve entirely.")
                    margin = float((np.asarray(boundary) - elbow) @ outward * 1000)
                    outside_count += margin < 0
                    if margin < least_cover["outward_margin_mm"]:
                        least_cover = {
                            "outward_margin_mm": round(margin, 3),
                            "steering_deg": float(angles[k]),
                        }
                clouds = [skin(k, ids) for ids, _ in regions]
                trees = [
                    BVHTree.FromPolygons(cloud.tolist(), triangles, all_triangles=True)
                    for cloud, (_, triangles) in zip(clouds, regions)
                ]
                if not trees[0].overlap(trees[1]):
                    continue
                contact_count += 1
                if not args.penetration:
                    continue
                depths = []
                for source_band, target_band in ((0, 1), (1, 0)):
                    cloud, target = clouds[source_band], clouds[target_band]
                    tree = trees[target_band]
                    for point in cloud[np.all((cloud >= target.min(0)) & (cloud <= target.max(0)), axis=1)]:
                        near, normal, _, distance = tree.find_nearest(point)
                        if np.dot(point - near, normal) >= 0:
                            continue
                        outward, n_out, _, _ = tree.ray_cast(point, normal)
                        inward, n_in, _, _ = tree.ray_cast(point, -normal)
                        if (
                            outward is not None
                            and inward is not None
                            and n_out.dot(normal) > 0.1
                            and n_in.dot(normal) < -0.1
                        ):
                            depths.append(distance * 1000)
                if depths and max(depths) > worst["max_mm"]:
                    worst = {
                        "max_mm": round(max(depths), 3),
                        "p95_mm_at_peak": round(float(np.quantile(depths, 0.95)), 3),
                        "steering_deg": float(angles[k]),
                    }
            result = {"sample_step_deg": args.collision_step, "intersecting_poses": contact_count}
            if name == "elbow":
                result["poses_with_exposed_elbow_on_outward_bisector"] = outside_count
                result["least_outer_sleeve_coverage"] = least_cover
            if args.penetration:
                result["inside_opposing_band"] = worst
            return result

        metrics = {}
        for side in (0, 1):
            arm_roles = (3 + side, 5 + side, 7 + side)
            for name, before, after in (("elbow", *arm_roles[:2]), ("cuff", *arm_roles[1:])):
                # Keep the same source garment vertices when corrective influences change.
                band, middle_v, bone_sections = (
                    ((0.4626, 0.6121), 0.53735, (0.4751, 0.5996))
                    if name == "elbow"
                    else ((0.8361, 0.9234), 0.88595, (0.79, 0.96))
                )
                side_sleeve = sleeve & np.isin(dominant, arm_roles)
                blend = side_sleeve & (uv[:, 1] >= band[0]) & (uv[:, 1] <= band[1])
                selected_edges = edges[np.all(blend[edges], axis=1)]
                ids, inverse = np.unique(selected_edges, return_inverse=True)
                pairs = inverse.reshape(-1, 2)
                reference = np.linalg.norm(neutral[ids][pairs[:, 1]] - neutral[ids][pairs[:, 0]], axis=1)
                usable = reference > 0.0005
                pairs, reference = pairs[usable], reference[usable]
                ring_mask = side_sleeve & (abs(uv[:, 1] - middle_v) < 0.00002)
                ring = np.flatnonzero(ring_mask)
                _, unique_u = np.unique(np.round(uv[ring, 0], 4), return_index=True)
                ring = ring[unique_u]
                neutral_area = section_area(neutral[ring])
                bones = []
                for reference_v, role in zip(bone_sections, (before, after)):
                    selected = side_sleeve & (abs(uv[:, 1] - reference_v) < 0.0125)
                    amounts = np.bincount(
                        joints[selected].ravel(), weights=weights[selected].ravel(), minlength=nj
                    )
                    eligible = (roles == role) | ((roles == 15 + side) & (name == "elbow"))
                    if not np.any(amounts[eligible] > 0):
                        raise ValueError("The sampled sleeve station has no contributing joint for its role.")
                    bones.append(int(np.argmax(np.where(eligible, amounts, -1))))
                reference_axes = np.linalg.solve(
                    neutral_matrices[bones], np.broadcast_to(neutral_hinge[side], (2, 3))[..., None]
                )
                samples = []
                for k in range(len(angles)):
                    positions = skin(k, ids)
                    edge_ratio = (
                        np.linalg.norm(positions[pairs[:, 1]] - positions[pairs[:, 0]], axis=1) / reference
                    )
                    frame = k // 4
                    phase = (k % 4) * 0.25
                    transforms = (1 - phase) * palette[frame, bones, :, :3] + phase * palette[
                        min(frame + 1, nf - 1), bones, :, :3
                    ]
                    matrices = role_matrices[k, roles[bones], :, :3] @ (transforms * width)
                    transported = unit((matrices @ reference_axes)[:, :, 0])
                    disagreement = np.degrees(np.arccos(np.clip(transported[0] @ transported[1], -1, 1)))
                    samples.append(
                        [
                            *np.quantile(edge_ratio, [0.01, 0.99]),
                            section_area(skin(k, ring)) / neutral_area,
                            disagreement,
                        ]
                    )
                samples = np.asarray(samples)
                result = {
                    "edge_count": len(reference),
                    "minimum_first_percentile_edge_length_ratio": extremum(samples, 0),
                    "maximum_99th_percentile_edge_length_ratio": extremum(samples, 1, True),
                    "minimum_ring_area_ratio": extremum(samples, 2),
                }
                if name == "elbow":
                    result["max_hinge_frame_disagreement_deg"] = extremum(samples, 3, True)
                bands = ((0.38, 0.515), (0.56, 0.69)) if name == "elbow" else ((0.77, 0.865), (0.906, 1.0))
                result["nonadjacent_sleeve_bands"] = check_fold(side, name, bands)
                metrics[f"{name}{side}"] = result
        return metrics

    wheel = (args.wheels / f"{args.model}.agm").read_bytes()
    wheel_version, vn, ix, _, _, _ = struct.unpack_from("<6I", wheel, 8)
    geometry = 64 if wheel_version == 8 else 32  # v8 has a 32-byte texture extension header
    wheel_xyz = np.frombuffer(wheel, "<f4", vn * 9, geometry).reshape(vn, 9)[:, :3] * width
    wheel_faces = np.frombuffer(wheel, "<u4", ix, geometry + vn * 36).reshape(-1, 3)
    tri = wheel_xyz[wheel_faces]
    # Only control-face geometry in the central 90 mm is tested. Deliberate
    # grasp contact on a handle and the paddle assemblies are outside this set.
    face_region = region(
        wheel_faces[np.all(abs(tri[:, :, 0]) < 0.045, axis=1) & np.all(tri[:, :, 2] > -0.015, axis=1)]
    )
    fascia = BVHTree.FromPolygons(wheel_xyz[face_region[0]].tolist(), face_region[1], all_triangles=True)

    held_rows = []
    if args.grasp:
        # These triangle ranges were matched vertex-for-vertex to the named
        # vendor LOD2 Handles/Solid1_4, Handles/Solid2 and Grips/grip_left/right.
        # The position hash detects geometry or face ordering changes.
        handle_ranges = {
            "artemis": ((46126, 4204, "f82b9dbe91fb3bb7"), (50330, 4208, "506fd244f5f40176")),
            "x29-plus": ((30511, 4073, "1d2e918d5a4e6f4e"), (34584, 4066, "4f92c4076d4dd72f")),
        }
        normalized_xyz = np.frombuffer(wheel, "<f4", vn * 9, 32).reshape(vn, 9)[:, :3]
        handles = []
        for start, count, digest in handle_ranges[args.model]:
            faces = wheel_faces[start : start + count]
            if hashlib.sha256(normalized_xyz[faces].tobytes()).hexdigest()[:16] != digest:
                raise ValueError("Handle triangle ranges need verification against the updated wheel CAD.")
            ids, local = region(faces)
            tree = BVHTree.FromPolygons(wheel_xyz[ids].tolist(), local, all_triangles=True)
            handles.append((wheel_xyz[ids, 0].mean(), tree))
        handles.sort(key=lambda item: item[0])
        checks = json.loads((args.drivers / f"{args.model}.checks.json").read_text())
        grasp_ids, neutral_patches, neutral_counts = [], [], []
        for side in range(2):
            ids = regions[f"glove{side}"][0][::5]
            points = neutral[ids]
            handle = handles[int(points[:, 0].mean() > 0)][1]
            distances = np.array([handle.find_nearest(q)[3] for q in points])
            grasp_ids.append(ids)
            neutral_patches.append(distances <= 0.003)
            neutral_counts.append(int(np.count_nonzero(distances <= 0.003)))

    pairs = [("glove0", "glove1"), ("forearm0", "forearm1"), ("upper0", "upper1")]
    for s, other in ((0, 1), (1, 0)):
        pairs.extend(
            [
                (f"glove{s}", f"forearm{other}"),
                (f"glove{s}", f"upper{other}"),
                (f"upper{s}", f"forearm{other}"),
            ]
        )
        pairs.extend((name + str(s), "central_torso") for name in ("glove", "forearm", "distal_upper"))
    contacts = {a + " / " + b: [] for a, b in pairs}

    def empty_depth():
        return {"max_mm": 0.0, "p95_mm_at_peak": 0.0, "steering_deg": None, "inside_vertices_at_peak": 0}

    depth_peaks = {a: empty_depth() for a, b in pairs if b == "central_torso"}
    opposite_depths = {}
    torso_indices, torso_faces = region(torso)
    # The left Valve glove is mirrored and has the opposite triangle winding.
    winding = {}
    if args.penetration:
        for name, (ids, faces) in regions.items():
            cloud = neutral[ids]
            triangles = cloud[np.asarray(faces)] - cloud.mean(0)
            winding[name] = np.sign(np.sum(triangles[:, 0] * np.cross(triangles[:, 1], triangles[:, 2])))

    def measure_depth(points, tree, target_points, sign, angle, peak_record, accepted_faces=None):
        lower, upper = target_points.min(0), target_points.max(0)
        points = points[np.all((points >= lower) & (points <= upper), axis=1)]
        depths = []
        for point in points:
            front, n_front, _, _ = tree.ray_cast(point, (0, 0, -1))
            if front is None or n_front.z * sign >= 0:
                continue
            back, n_back, _, _ = tree.ray_cast(point, (0, 0, 1))
            if back is None or n_back.z * sign <= 0:
                continue
            _, _, nearest_face, distance = tree.find_nearest(point)
            if accepted_faces is None or accepted_faces[nearest_face]:
                depths.append(distance * 1000)
        if depths and max(depths) > peak_record["max_mm"]:
            peak_record.update(
                max_mm=round(max(depths), 3),
                p95_mm_at_peak=round(float(np.quantile(depths, 0.95)), 3),
                steering_deg=float(angle),
                inside_vertices_at_peak=len(depths),
            )

    contacts.update({"glove0 / central_wheel": [], "glove1 / central_wheel": []})
    phase_step = round(args.collision_step / 0.75)
    palms = np.empty((961, 2, 3))
    wrist_bends = np.empty((961, 2, 3))
    selected = np.concatenate(palm_ids)
    halves = (slice(None, len(palm_ids[0])), slice(len(palm_ids[0]), None))
    for k, angle in enumerate(angles):
        sample_contact = k % phase_step == 0
        xyz = skin(k, slice(None) if sample_contact else selected)
        for side in range(2):
            ids = palm_ids[side]
            points = xyz[ids] if sample_contact else xyz[halves[side]]
            center = points.mean(0)
            palms[k, side] = center
            P, Q = neutral[ids] - neutral[ids].mean(0), points - center
            u, _, vh = np.linalg.svd(P.T @ Q)
            rot = vh.T @ np.diag((1, 1, np.linalg.det(vh.T @ u.T))) @ u.T
            forward, lateral, palm_normal = (rot @ vector for vector in palm_basis[side])
            sh, el, wr = skeleton[k, side]
            fore = unit(wr - el)
            hinge = unit(np.cross(el - sh, fore))
            radial = unit(lateral - fore * np.dot(fore, lateral))
            wrist_bends[k, side] = [
                np.arctan2(np.dot(fore, palm_normal), np.dot(fore, forward)),
                np.arctan2(np.dot(fore, lateral), np.dot(fore, forward)),
                np.arctan2(np.dot(np.cross(hinge, radial), fore), np.dot(hinge, radial)),
            ]
        if not sample_contact:
            continue
        trees = {
            name: BVHTree.FromPolygons(xyz[ids].tolist(), faces, all_triangles=True)
            for name, (ids, faces) in regions.items()
        }
        full_torso = None
        for a, b in pairs:
            hit_count = len(trees[a].overlap(trees[b]))
            contacts[a + " / " + b].append(hit_count)
            if not args.penetration or not hit_count:
                continue
            if b == "central_torso":
                if full_torso is None:
                    body_points = xyz[torso_indices]
                    full_torso = BVHTree.FromPolygons(body_points.tolist(), torso_faces, all_triangles=True)
                measure_depth(xyz[regions[a][0]], full_torso, body_points, 1, angle, depth_peaks[a], core)
            else:
                # Check both directions because the deepest point can lie on either garment.
                for source_name, target_name in ((a, b), (b, a)):
                    record = opposite_depths.setdefault(f"{source_name} into {target_name}", empty_depth())
                    measure_depth(
                        xyz[regions[source_name][0]],
                        trees[target_name],
                        xyz[regions[target_name][0]],
                        winding[target_name],
                        angle,
                        record,
                    )
        r = np.radians(-angle)
        c, s = np.cos(r), np.sin(r)
        into_wheel = np.array([[c, -s, 0], [s, c, 0], [0, 0, 1]])
        for side in range(2):
            key = f"glove{side}"
            ids, faces = regions[key]
            tree = BVHTree.FromPolygons((xyz[ids] @ into_wheel.T).tolist(), faces, all_triangles=True)
            contacts[key + " / central_wheel"].append(len(tree.overlap(fascia)))

        if args.grasp and k % 4 == 0:
            knot = k // 4
            previous = knot - int(np.sign(angle))
            for side in range(2):
                if not checks[knot]["hands"][side]["held"]:
                    continue
                points = xyz[grasp_ids[side]] @ into_wheel.T
                handle = handles[int(points[:, 0].mean() > 0)][1]
                distances = np.array([handle.find_nearest(q)[3] for q in points]) * 1000
                held_rows.append(
                    {
                        "steering_deg": float(angle),
                        "side": side,
                        "arriving": not checks[previous]["hands"][side]["held"],
                        "near_vertices": int(np.count_nonzero(distances <= 3)),
                        "near_ratio_to_neutral": round(
                            float(np.count_nonzero(distances <= 3) / neutral_counts[side]), 3
                        ),
                        "former_contact_median_gap_mm": round(
                            float(np.median(distances[neutral_patches[side]])), 2
                        ),
                    }
                )

    def peak(values, sample_angles, scale=1):
        index = np.unravel_index(np.nanargmax(values), values.shape)
        result = {
            "value": round(float(values[index]) * scale, 3),
            "steering_deg": float(sample_angles[index[0]]),
        }
        if values.ndim > 1:
            result["side"] = int(index[1])
        return result

    reported_contacts = {}
    sampled_angles = angles[::phase_step]
    for name, counts in contacts.items():
        counts = np.asarray(counts)
        hit = sampled_angles[counts > 0]
        runs = (
            np.split(hit, np.flatnonzero(np.diff(hit) > args.collision_step + 0.01) + 1) if len(hit) else []
        )
        reported_contacts[name] = {
            "samples": len(hit),
            "peak_triangle_pairs": int(counts.max()),
            "peak_steering_deg": float(sampled_angles[counts.argmax()]) if len(hit) else None,
            "intervals_deg": [[float(r[0]), float(r[-1])] for r in runs],
        }
    lo = np.arange(961) // 4
    blend = (np.arange(961) % 4).reshape(-1, 1, 1, 1) * 0.25
    authored = frames[lo] * (1 - blend) + frames[np.minimum(lo + 1, 240)] * blend
    drift = np.linalg.norm(skeleton - authored[:, :, :3], axis=-1)
    bends = np.degrees(np.unwrap(wrist_bends, axis=0))
    bends -= bends[480].copy()
    bending = {}
    for dim, name in enumerate(("palm_flexion_plane", "palm_deviation_plane", "forearm_axial_rotation")):
        series = bends[:, :, dim]
        bending[name] = [
            {"min": round(float(series[:, i].min()), 2), "max": round(float(series[:, i].max()), 2)}
            for i in range(2)
        ]
    elbow_to_sh = unit(skeleton[:, :, 0] - skeleton[:, :, 1])
    elbow_to_wr = unit(skeleton[:, :, 2] - skeleton[:, :, 1])
    elbow_flex = 180 - np.degrees(np.arccos(np.clip(np.sum(elbow_to_sh * elbow_to_wr, axis=2), -1, 1)))
    radius = np.linalg.norm(palms[:, :, :2], axis=2)
    closest = np.unravel_index(np.argmin(radius), radius.shape)
    report = {
        "model": args.model,
        "driver_sha256": hashlib.sha256(source).hexdigest(),
        "wheel_sha256": hashlib.sha256(wheel).hexdigest(),
        "fit": f"native {'adjusted' if args.fit else 'default'}, authored width, stationary cockpit, both shirtsleeves and torso present",
        "collision_samples": len(sampled_angles),
        "collision_step_deg": args.collision_step,
        "motion_samples": len(angles),
        "motion_step_deg": 0.75,
        "contacts": reported_contacts,
        "max_authored_to_native_mm": {
            name: peak(drift[:, :, i], angles, 1000) for i, name in enumerate(("shoulder", "elbow", "wrist"))
        },
        "max_motion_step_mm": {
            name: peak(np.linalg.norm(np.diff(values, axis=0), axis=-1), angles[1:], 1000)
            for name, values in (("palm", palms), ("wrist", skeleton[:, :, 2]), ("elbow", skeleton[:, :, 1]))
        },
        "closest_palm_to_shaft_xy_mm": {
            "value": round(float(radius[closest]) * 1000, 3),
            "steering_deg": float(angles[closest[0]]),
            "side": int(closest[1]),
        },
        "elbow_flex_deg": [round(float(elbow_flex.min()), 2), round(float(elbow_flex.max()), 2)],
        "palm_orientation_proxy_deg_from_neutral": bending,
        "method": [
            "Counts are discrete skinned triangle-surface intersections, not penetration depths.",
            "Central torso means |x−shoulder midpoint|<115 mm and below the shoulder line by 35 mm. Distal upper arms exclude the proximal 30%.",
            "Central wheel means the front 90 mm wide strip of CAD, excluding intentional handle grasp. Adjacent skin segments and shoulder seams are not collision pairs.",
            "Palm orientation uses a least-squares rotation of a central metacarpal patch, with axial rotation referenced to the elbow hinge plane. These are neutral-relative movement proxies, not clinical anatomical limits.",
            "Side numbers follow the driver asset's fit-frame ordering. Results apply to the sampled fit and steering angles.",
        ],
    }
    args.output.parent.mkdir(parents=True, exist_ok=True)
    if applied_fit is not None:
        report["native_calibration"] = {
            "requested_seat_height_distance_shoulder_factor_lean": args.fit or [0, 0, 1, 0],
            "applied_seat_height_distance_shoulder_factor_lean": [round(v, 6) for v in applied_fit[:4]],
            "root_correction_m": [round(v, 6) for v in applied_fit[4:7]],
            "limited": bool(applied_fit[7]),
        }
    if args.joints:
        report["skinned_joint_deformation"] = joint_metrics()
        report["method"].append(
            "Joint edge strain uses matching source-garment UV bands around the elbow and cuff "
            "and exceed 0.5 mm at neutral. Edge and cloth-ring area ratios are relative to the same asset's "
            "neutral pose. Ring locations remain fixed across changes to skinning weights. Elbow frame "
            "disagreement compares the neutral elbow-plane normal transported independently by the actual "
            "skinning transforms on the two sides of the elbow. The same-sleeve intersections compare disjoint longitudinal UV bands separated by at least 0.04 in V. Optional fold depth requires a vertex bracketed by outward-facing triangles along the target band normal. Elbow outer coverage measures from the skeletal elbow to the first sleeve surface hit by a ray cast inward along the bend-plane bisector; negative means the joint protrudes."
        )
    if args.grasp:
        report["held_handle_contact"] = {
            "sampled_held_hands": len(held_rows),
            "neutral_vertices_within_3_mm": neutral_counts,
            "smallest_contact_ratio": min(held_rows, key=lambda row: row["near_ratio_to_neutral"]),
            "arrivals": [row for row in held_rows if row["arriving"]],
        }
        report["method"].append(
            "Held states come from the same cook's checks.json. Every fifth glove vertex is measured "
            "against the nearest actual vendor handle in wheel coordinates. The 3 mm contact count "
            "is compared with that glove's neutral count. Former-patch gap measures displacement of "
            "the neutral contact vertices; actual wraps may use another finger or palm patch."
        )
    if args.penetration:
        report["central_torso_penetration"] = depth_peaks
        report["opposite_limb_penetration"] = opposite_depths
        report["method"].append(
            "At mesh contact, vertices bracketed by outward front and back torso surfaces along cockpit Z "
            "are inside. Depth is the distance to the nearest torso triangle, retained only when that "
            "triangle lies in the central torso region. Opposing limb pairs use the same bracket test in both directions. Open cuffs and boundaries between garment regions can exclude samples."
        )
    args.output.write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(f"Wrote {args.output}")


if __name__ == "__main__":
    if "--" in sys.argv and "bpy" in sys.modules:
        split = sys.argv.index("--")
        audit(arguments(sys.argv[split + 2 :]), Path(sys.argv[split + 1]))
    else:
        launch(arguments(sys.argv[1:]), sys.argv[1:])
