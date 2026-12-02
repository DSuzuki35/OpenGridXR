"""Cook GSI's supplied Artemis and X29+ realtime GLBs into indexed AGM v8.

Run from the repository root with Python, NumPy, Pillow, etcpak, meshoptimizer
and Blender 4.5 or newer (or the bpy module, see --blender):
    python scripts/build-gsi-realtime-wheels.py <extracted GSI package>

The source package is an offline build input. LOD1 supplies the whole wheel
with its matching baked maps at the supplier's full texel density. Textures
are stored block-compressed (BC7) with their complete, offline-filtered mip
chains, so the runtime neither stores RGBA8 nor filters mips while loading.
The runtime uses only the AGM and its staging manifest. Source CAD and original
PBR texture files stay local.
"""

import argparse
import hashlib
import io
import json
import shutil
import struct
import subprocess
import sys
import tempfile
from pathlib import Path

import etcpak
import meshoptimizer
import numpy as np
from PIL import Image

BC7_UNORM, BC7_UNORM_SRGB = 98, 99  # DXGI_FORMAT values stored in the AGM v8 header


class Glb:
    def __init__(self, path):
        data = path.read_bytes()
        (size,) = struct.unpack_from("<I", data, 12)
        self.doc = json.loads(data[20 : 20 + size])
        self.buffer = memoryview(data)[28 + size :]

    def accessor(self, index):
        acc = self.doc["accessors"][index]
        view = self.doc["bufferViews"][acc["bufferView"]]
        components = {"VEC2": 2, "VEC3": 3, "SCALAR": 1}[acc["type"]]
        dtype = np.dtype({5126: "<f4", 5123: "<u2", 5125: "<u4", 5121: "u1"}[acc["componentType"]])
        return np.ndarray(
            (acc["count"], components),
            dtype,
            self.buffer,
            view.get("byteOffset", 0) + acc.get("byteOffset", 0),
            (view.get("byteStride", dtype.itemsize * components), dtype.itemsize),
        )

    def texture(self, ref):
        tex = self.doc["textures"][ref["index"]]
        image = self.doc["images"][tex["source"]]
        view = self.doc["bufferViews"][image["bufferView"]]
        start = view.get("byteOffset", 0)
        with Image.open(io.BytesIO(self.buffer[start : start + view["byteLength"]])) as source:
            return source.convert("RGB")

    def parts(self):
        def visit(index, parent, path):
            node = self.doc["nodes"][index]
            x, y, z, w = node.get("rotation", (0, 0, 0, 1))
            local = np.eye(4)
            local[:3, :3] = np.array(
                [
                    [1 - 2 * (y * y + z * z), 2 * (x * y - z * w), 2 * (x * z + y * w)],
                    [2 * (x * y + z * w), 1 - 2 * (x * x + z * z), 2 * (y * z - x * w)],
                    [2 * (x * z - y * w), 2 * (y * z + x * w), 1 - 2 * (x * x + y * y)],
                ]
            ) * node.get("scale", (1, 1, 1))
            local[:3, 3] = node.get("translation", (0, 0, 0))
            if "matrix" in node:
                local = np.array(node["matrix"]).reshape(4, 4).T
            world = parent @ local
            names = path + (node["name"],)
            if "mesh" in node:
                for primitive in self.doc["meshes"][node["mesh"]]["primitives"]:
                    attr = primitive["attributes"]
                    pos = self.accessor(attr["POSITION"]) @ world[:3, :3].T + world[:3, 3]
                    normal = self.accessor(attr["NORMAL"]) @ np.linalg.inv(world[:3, :3])
                    normal /= np.maximum(np.linalg.norm(normal, axis=1, keepdims=True), 1e-15)
                    indices = self.accessor(primitive["indices"]).reshape(-1, 3).astype("<u4")
                    if np.linalg.det(world[:3, :3]) < 0:
                        indices = indices[:, [0, 2, 1]]
                    uv = (
                        self.accessor(attr["TEXCOORD_0"]).copy()
                        if "TEXCOORD_0" in attr
                        else np.zeros((len(pos), 2))
                    )
                    yield names, primitive["material"], pos, normal, uv, indices
            for child in node.get("children", ()):
                yield from visit(child, world, names)

        for root in self.doc["scenes"][self.doc.get("scene", 0)]["nodes"]:
            yield from visit(root, np.eye(4), ())


def source_tangents(parts, blender):
    """Resolve the OpenGL normal map in Blender's MikkTSpace corner frames."""
    with tempfile.TemporaryDirectory(prefix="gsi-wheel-tangents-") as folder:
        source, result = Path(folder) / "mesh.npz", Path(folder) / "tangents.npz"
        streams = {"parts": len(parts)}
        for i, (_, _, pos, n, uv, tris) in enumerate(parts):
            streams.update(
                {
                    f"p{i}": pos.astype("f4"),
                    f"n{i}": n.astype("f4"),
                    f"u{i}": uv.astype("f4"),
                    f"i{i}": tris.astype("i4"),
                }
            )
        np.savez(source, **streams)
        helper = Path(__file__).with_name("gsi-mikk-tangents.py")
        if blender == "bpy":
            # The pip "bpy" module runs the same helper without a Blender install.
            command = [sys.executable, str(helper), "--", str(source), str(result)]
        else:
            command = [blender, "--background", "--factory-startup", "--threads", "1",
                       "--python-exit-code", "1", "--python", str(helper), "--", str(source), str(result)]
        subprocess.run(command, check=True)
        with np.load(result) as data:
            return [data[str(i)] for i in range(len(parts))]


def orthogonal_tangents(normal, tangent=None):
    """Return a unit tangent and handedness even on untextured/degenerate UVs."""
    normal = np.asarray(normal, dtype=np.float64)
    axis = np.zeros_like(normal)
    axis[:, 2] = np.abs(normal[:, 2]) < 0.9
    axis[:, 1] = 1 - axis[:, 2]
    fallback = np.cross(axis, normal)
    # Mikk may differ by one float ULP across parallel reductions. Quantize
    # below 0.02 degrees before rebuilding a normalized orthogonal frame.
    xyz = fallback if tangent is None else np.rint(tangent[:, :3].astype(np.float64) * 4096) / 4096
    xyz -= normal * np.sum(normal * xyz, axis=1, keepdims=True)
    length = np.linalg.norm(xyz, axis=1)
    xyz[length < 1e-6] = fallback[length < 1e-6]
    xyz /= np.linalg.norm(xyz, axis=1, keepdims=True)
    sign = np.ones(len(normal)) if tangent is None else np.where(tangent[:, 3] < 0, -1, 1)
    return np.column_stack((xyz, sign)).astype("<f4")


def frame_vertices(pos, normal, uv, faces, corners):
    """Split only shared corners for which Mikk produced distinct tangent frames."""
    corner_vertices = faces.reshape(-1)
    corner_frame = orthogonal_tangents(normal[corner_vertices], corners.reshape(-1, 4))
    key = np.column_stack((corner_vertices, np.round(corner_frame, 6)))
    _, keep, inverse = np.unique(key, axis=0, return_index=True, return_inverse=True)
    original = corner_vertices[keep]
    return pos[original], normal[original], uv[original], corner_frame[keep], inverse.reshape(-1, 3)


def material_patch(material, textures, box, size):
    pbr = material["pbrMetallicRoughness"]

    def sample(reference):
        image = textures[reference["index"]].crop(box).resize(size, Image.Resampling.LANCZOS)
        return np.asarray(image, dtype=np.float32) / 255

    base = sample(pbr["baseColorTexture"])
    if "emissiveTexture" in material:
        # The runtime lights use this authored ink to modulate the live device color.
        base = np.maximum(base, sample(material["emissiveTexture"]))
    orm = sample(pbr["metallicRoughnessTexture"])
    # Recalculate the blue component after downsampling the unit normal.
    # Fine source detail stays tangent-space, independent of geometry density.
    detail = sample(material["normalTexture"]) * 2 - 1
    detail /= np.maximum(np.linalg.norm(detail, axis=2, keepdims=True), 1e-9)
    albedo_ao = np.dstack((base, orm[:, :, 0]))
    normal_rm = np.dstack((detail[:, :, :2] * 0.5 + 0.5, orm[:, :, 1:]))
    return tuple(
        Image.fromarray(np.uint8(np.clip(value, 0, 1) * 255 + 0.5)) for value in (albedo_ao, normal_rm)
    )


FRONT_TEXELS_PER_MM, REAR_TEXELS_PER_MM = 5.5, 2.6


def source_density(names, pos, uv, tris, source_size, has_lights):
    """Fraction of the supplier's texel density kept for a part.

    Block compression leaves room for the supplier's density on the surfaces a
    driver sees. A headset resolves roughly 3-5 pixels per millimetre at arm's
    length, so tiles the supplier baked far denser than that (the grips reach
    9.6 texels/mm) are capped; shells and brackets behind the faceplate keep
    about half of that.
    """
    if names[0] == "Artemis_Source" and names[-1] == "Screen":
        return 0.34  # The live dashboard replaces this baked fallback image.
    if has_lights:
        return 1.0
    edge1, edge2 = pos[tris[:, 1]] - pos[tris[:, 0]], pos[tris[:, 2]] - pos[tris[:, 0]]
    surface_mm2 = np.linalg.norm(np.cross(edge1, edge2), axis=1).sum() / 2 * 1e6
    texel = uv * source_size
    first, second = texel[tris[:, 1]] - texel[tris[:, 0]], texel[tris[:, 2]] - texel[tris[:, 0]]
    texels = np.abs(first[:, 0] * second[:, 1] - first[:, 1] * second[:, 0]).sum() / 2
    if surface_mm2 <= 0 or texels <= 0:
        return 1.0
    rear = pos[:, 2].max() < -0.003 or "back body" in names[-1].lower() or names[-1] == "Backbody" \
        or "board" in names[-1].lower()
    target = REAR_TEXELS_PER_MM if rear else FRONT_TEXELS_PER_MM
    return float(min(1.0, target / np.sqrt(texels / surface_mm2)))


def pack_patches(patches):
    """Use a skyline to pack component rectangles with their UV island gutters."""
    order = sorted(patches, key=lambda k: (-patches[k].height, -patches[k].width))
    best = None
    # Direct3D feature level 11_0 guarantees 16384-texel textures. The loader accepts 8192.
    for width in range(3072, 8193, 256):
        skyline = np.zeros(width, dtype=np.int32)
        placements = {}
        for index in order:
            w, h = patches[index].size
            if w > width:
                break
            edges = np.flatnonzero(skyline[1:] != skyline[:-1]) + 1
            candidates = np.unique(np.clip(np.r_[0, edges, edges - w, width - w], 0, width - w))

            def cost(x, heights, patch_width):
                span = heights[x : x + patch_width]
                y = int(span.max())
                return (y, y * patch_width - int(span.sum()), x)

            y, _, x = min(cost(int(x), skyline, w) for x in candidates)
            skyline[x : x + w] = y + h
            placements[index] = (x, y)
        height = -(-int(skyline.max()) // 256) * 256  # clean halving for nine mip levels
        if (
            len(placements) == len(order)
            and height <= 4096
            and (best is None or width * height < best[0] * best[1])
        ):
            best = (width, height, placements)
    if best is None:
        raise ValueError("Model patches exceed maximum native texture size")
    return best


def packed_atlas(glb, parts, layout):
    """Repack the supplier's per-part texture tiles into one atlas."""
    patches, material_patches, transforms = {}, {}, {}
    densities = {}
    for mat_id, material in enumerate(glb.doc["materials"][:2]):
        pbr = material["pbrMetallicRoughness"]
        refs = [pbr["baseColorTexture"], pbr["metallicRoughnessTexture"], material["normalTexture"]]
        if "emissiveTexture" in material:
            refs.append(material["emissiveTexture"])
        textures = {ref["index"]: glb.texture(ref) for ref in refs}
        source_size = np.array(next(iter(textures.values())).size)
        for index, (names, mat, pos, n, uv, tris) in enumerate(parts):
            if mat != mat_id:
                continue
            lo = np.maximum(0, np.floor(uv.min(0) * source_size).astype(int) - 4)
            hi = np.minimum(source_size, np.ceil(uv.max(0) * source_size).astype(int) + 4)
            density = source_density(names, pos, uv, tris, source_size, index in layout)
            densities[index] = density
            size = tuple(np.maximum(4, np.ceil((hi - lo) * density).astype(int)))
            local_uv = (uv * source_size - lo) / (hi - lo)
            patches[index], material_patches[index] = material_patch(material, textures, (*lo, *hi), size)
            transforms[index] = local_uv * np.array(size)
    # The opaque black-glass bezel has a real bevel around the screen and real
    # holes for the shift lights. Reflection comes from its CAD normals. Its
    # untextured glTF material supplies the RGB, roughness and metal constants.
    for index, (names, mat, _, normals, _, _) in enumerate(parts):
        if names[-1] != "Screen_Bezel_Glass":
            continue
        roughness = glb.doc["materials"][mat]["pbrMetallicRoughness"]
        base = np.asarray(roughness["baseColorFactor"][:3])
        srgb = np.where(base <= 0.0031308, 12.92 * base, 1.055 * base ** (1 / 2.4) - 0.055)
        side = 8
        color = tuple(np.uint8(srgb * 255 + 0.5)) + (255,)
        patches[index] = Image.new("RGBA", (side, side), color)
        surface = (
            128,
            128,
            round(255 * roughness["roughnessFactor"]),
            round(255 * roughness["metallicFactor"]),
        )
        material_patches[index] = Image.new("RGBA", (side, side), surface)
        transforms[index] = np.full((len(normals), 2), side / 2)
    width, height, placements = pack_patches(patches)
    occupied = sum(patch.width * patch.height for patch in patches.values())
    atlas = Image.new("RGBA", (width, height), (0, 0, 0, 255))
    material_atlas = Image.new("RGBA", atlas.size, (128, 128, 255, 0))
    for index, patch in patches.items():
        atlas.paste(patch, placements[index])
        material_atlas.paste(material_patches[index], placements[index])
        transforms[index] = (transforms[index] + placements[index]) / np.array(atlas.size)
    full = sum(1 for value in densities.values() if value >= 0.999)
    return atlas, material_atlas, transforms, {
        "atlas_occupancy": round(occupied / (width * height), 4),
        "parts_at_supplier_density": full,
        "parts_capped": len(densities) - full,
    }


def _halve(image):
    height, width = image.shape[:2]
    even = image[: height // 2 * 2, : width // 2 * 2]
    return 0.25 * (even[0::2, 0::2] + even[0::2, 1::2] + even[1::2, 0::2] + even[1::2, 1::2])


def mip_chains(atlas, material_atlas):
    """Filter both atlases offline. Returns [(albedo RGBA8, material RGBA8)] from the base down.

    Albedo is averaged in linear light. Normals are averaged as vectors; the
    shortening of the averaged normal measures how much surface detail a level
    can no longer show, and is added to roughness (Toksvig). Distant or oblique
    bevels therefore become a broad soft highlight instead of sparkling.
    """
    albedo = np.asarray(atlas, dtype=np.float32) / 255
    linear = np.where(albedo[..., :3] <= 0.04045, albedo[..., :3] / 12.92,
                      ((albedo[..., :3] + 0.055) / 1.055) ** 2.4)
    color = np.dstack((linear, albedo[..., 3]))
    surface = np.asarray(material_atlas, dtype=np.float32) / 255
    xy = surface[..., :2] * 2 - 1
    normal = np.dstack((xy, np.sqrt(np.clip(1 - np.sum(xy * xy, axis=2), 0, 1))))
    alpha2 = surface[..., 2] ** 4  # glTF perceptual roughness -> GGX alpha squared
    metal = surface[..., 3]
    levels = [(np.asarray(atlas).copy(), np.asarray(material_atlas).copy())]
    while min(color.shape[:2]) >= 8:
        color, normal, alpha2, metal = _halve(color), _halve(normal), _halve(alpha2), _halve(metal)
        length = np.clip(np.linalg.norm(normal, axis=2), 1e-4, 1)
        variance = np.clip((1 - length) / length, 0, 0.5)
        unit = normal / length[..., None]
        rough = np.sqrt(np.sqrt(np.clip(alpha2 + variance * variance, 0, 1)))
        srgb = np.where(color[..., :3] <= 0.0031308, 12.92 * color[..., :3],
                        1.055 * np.clip(color[..., :3], 0, 1) ** (1 / 2.4) - 0.055)
        levels.append((
            np.uint8(np.clip(np.dstack((srgb, color[..., 3])), 0, 1) * 255 + 0.5),
            np.uint8(np.clip(np.dstack((unit[..., :2] * 0.5 + 0.5, rough, metal)), 0, 1) * 255 + 0.5),
        ))
    return levels


def bc7(image):
    """BC7 blocks of an RGBA8 image, edge-padded to whole 4x4 blocks."""
    height, width = image.shape[:2]
    padded = np.pad(image, ((0, -height % 4), (0, -width % 4), (0, 0)), mode="edge")
    return etcpak.compress_bc7(np.ascontiguousarray(padded).tobytes(), padded.shape[1], padded.shape[0])


def optimized_triangles(tris, vertex_count):
    """Reorder one part's triangles for the post-transform vertex cache."""
    flat = np.ascontiguousarray(tris, dtype=np.uint32).ravel()
    result = np.empty_like(flat)
    meshoptimizer.optimize_vertex_cache(result, flat, len(flat), vertex_count)
    return result.reshape(-1, 3)


def light_layout(slug, parts):
    """Resolve named CAD meshes to simOS channels or the X29+ virtual profile."""
    groups = {}

    def center(part):
        pos = part[2]
        return (pos.min(0) + pos.max(0)) * 0.5

    def sequence(selected, first, axis, reverse=False):
        selected.sort(key=lambda index: center(parts[index])[axis], reverse=reverse)
        for i, index in enumerate(selected):
            groups[index] = first + i

    def select(test):
        return [i for i, (names, *_) in enumerate(parts) if test(names)]

    if slug == "x29-plus":
        for side in range(2):
            caps = select(lambda names: names[-1].startswith("Button cap_fracturepart"))
            sequence([i for i in caps if (center(parts[i])[0] > 0) == bool(side)], side * 5, 1, True)
        sequence(select(lambda n: n[-1].startswith("Mini button_fracturepart")), 10, 0)
        sequence(select(lambda n: n[-1].startswith("X29-2 front rotary diffuser_fracturepart")), 12, 0)
        sequence(select(lambda n: n[-1].startswith("Lightbar_LEDS_Left")), 14, 1)
        sequence(select(lambda n: n[-1].startswith("Lightbar_LEDS_Middle")), 18, 0)
        sequence(select(lambda n: n[-1].startswith("Lightbar_LEDS_Right")), 33, 1, True)
        for i in select(lambda n: n[-1].startswith("X29-2 multi diffuser.1 ")):
            groups[i] = 37 + int(parts[i][0][-1].split()[-1])
    else:
        for wheel, bank in enumerate(["Left", "Middle", "Right"]):
            ring = [i for i, (names, *_) in enumerate(parts) if "Rotary_Lights_" + bank in names]
            for i in ring:
                # CAD child 1 is at nine o'clock; child 3 is at twelve.
                groups[i] = 24 + 8 * wheel + (int(parts[i][0][-1].split()[0]) - 3) % 8
        for side in range(2):
            caps = select(lambda names: "Front_Buttons" in names)
            caps = [i for i in caps if (center(parts[i])[0] > 0) == bool(side)]
            # Outer upper, adjacent upper, mini, then the three inner/lower caps.
            caps.sort(
                key=lambda i: (
                    -abs(center(parts[i])[0])
                    if abs(center(parts[i])[0]) > 0.085
                    else -0.07 - center(parts[i])[1] * 0.1
                )
            )
            for ordinal, index in enumerate(caps):
                first = side * 12 + 2 * ordinal
                groups[index] = (first + 1, first) if ordinal == 0 else (first, first + 1)
    return groups


def split_button(pos, norm, uv, tangents, tris, upper, lower):
    """Bisect crossing triangles so a pair of independently wired LEDs meets cleanly."""
    data = np.column_stack((pos, norm, uv, tangents))
    mid = (pos[:, 1].max() + pos[:, 1].min()) * 0.5
    for side, group in [(1, upper), (-1, lower)]:
        d = (pos[:, 1] - mid) * side
        inside = np.all(d[tris] >= 0, axis=1)
        if inside.any():
            keep, inv = np.unique(tris[inside], return_inverse=True)
            yield pos[keep], norm[keep], uv[keep], tangents[keep], group, inv.reshape(-1, 3)
        crossing = tris[(np.min(d[tris], axis=1) < 0) & (np.max(d[tris], axis=1) > 0)]
        clipped = []
        for tri in crossing:
            polygon = []
            for a, b in zip(tri, np.roll(tri, -1)):
                if d[a] >= 0:
                    polygon.append(data[a])
                if (d[a] > 0 and d[b] < 0) or (d[a] < 0 and d[b] > 0):
                    polygon.append(data[a] + (data[b] - data[a]) * (d[a] / (d[a] - d[b])))
            for j in range(1, len(polygon) - 1):
                clipped.extend([polygon[0], polygon[j], polygon[j + 1]])
        if clipped:
            verts, inv = np.unique(np.array(clipped), axis=0, return_inverse=True)
            normals = verts[:, 3:6]
            normals /= np.linalg.norm(normals, axis=1, keepdims=True)
            yield (
                verts[:, :3],
                normals,
                verts[:, 6:8],
                orthogonal_tangents(normals, verts[:, 8:12]),
                group,
                inv.reshape(-1, 3),
            )


def artemis_indicators(path, pos, uv, tris):
    """Small emitters sit over the manufacturer's printed dots on three shared strips."""
    lo, hi = pos.min(0), pos.max(0)
    center = (lo + hi) * 0.5
    if "Screen_Lights" in path:
        if hi[0] - lo[0] > 0.06:
            targets = [
                (55 + i, x, center[1]) for i, x in enumerate(np.linspace(hi[0] - 0.0013, lo[0] + 0.0013, 15))
            ]
        else:
            channels = range(51, 55) if center[0] > 0 else range(73, 69, -1)
            targets = [
                (c, center[0], y) for c, y in zip(channels, np.linspace(lo[1] + 0.0013, hi[1] - 0.0013, 4))
            ]
        radius = 0.00065
    elif path[-1] == "Plane":
        # Projection of simOS Artemis blueprint indices 48–50 onto the plain
        # black source auxiliary panel. The GLB has no emissive marks here.
        targets = [(48, 0.055, -0.0084), (49, 0.055, 0.00035), (50, 0.055, 0.0089)]
        radius = 0.0008
    else:
        return
    # Find the source UV beneath the emitter so it blends into the original
    # artwork when live output is disabled. Prefer a front-facing surface.
    points = pos[tris]
    first = points[:, 1, :2] - points[:, 0, :2]
    second = points[:, 2, :2] - points[:, 0, :2]
    determinant = first[:, 0] * second[:, 1] - first[:, 1] * second[:, 0]
    usable = abs(determinant) > 1e-12
    denominator = np.where(usable, determinant, 1)
    for channel, x, y in targets:
        rel = np.array([x, y]) - points[:, 0, :2]
        a = (rel[:, 0] * second[:, 1] - rel[:, 1] * second[:, 0]) / denominator
        b = (first[:, 0] * rel[:, 1] - first[:, 1] * rel[:, 0]) / denominator
        valid = np.flatnonzero(usable & (a >= -1e-5) & (b >= -1e-5) & (a + b <= 1.00001))
        if len(valid) == 0:
            raise ValueError(f"Indicator {channel} is outside {path[-1]}")
        idx = valid[np.argmax(points[valid, :, 2].mean(1))]
        source_uv = uv[tris[idx]]
        tex = source_uv[0] + a[idx] * (source_uv[1] - source_uv[0]) + b[idx] * (source_uv[2] - source_uv[0])
        angles = np.arange(12) * 2 * np.pi / 12
        vertices = np.column_stack(
            (
                x + radius * np.cos(angles),
                y + radius * np.sin(angles),
                np.full(12, 0.01206 if path[-1] == "Plane" else hi[2] + 0.00004),
            )
        )
        yield (
            channel,
            vertices,
            np.tile([0, 0, 1], (12, 1)),
            np.tile(tex, (12, 1)),
            np.array([[0, i, i + 1] for i in range(1, 11)]),
        )


def cook(path, slug, output, blender, lod):
    glb = Glb(path)
    parts = list(glb.parts())
    low = np.min([p.min(0) for _, _, p, *_ in parts], axis=0)
    high = np.max([p.max(0) for _, _, p, *_ in parts], axis=0)
    width = high[0] - low[0]
    source_triangles = sum(len(part[-1]) for part in parts)
    layout = light_layout(slug, parts)
    frames = source_tangents(parts, blender)
    atlas, material_atlas, packed_uv, packing = packed_atlas(glb, parts, layout)
    vertices, indices, tangent_streams, reports = [], [], [], []
    vertex_count = 0

    def append(pos, norm, uv, group, tris, tangent=None):
        nonlocal vertex_count
        vertices.append(np.column_stack((pos / width, norm, uv, np.full(len(pos), group))).astype("<f4"))
        indices.append((optimized_triangles(tris, len(pos)) + vertex_count).astype("<u4").ravel())
        tangent_streams.append(orthogonal_tangents(norm) if tangent is None else tangent.astype("<f4"))
        vertex_count += len(pos)

    # The driver looks along -Z. Drawing the parts nearest the driver first lets
    # the depth test reject most hidden casing before it is shaded.
    order = sorted(range(len(parts)), key=lambda i: -float(parts[i][2][:, 2].mean()))
    for index in order:
        names, material, pos, norm, uv, tris = parts[index]
        if material >= 2 and names[-1] != "Screen_Bezel_Glass":
            # The clear centre pane would hide the live dashboard in the opaque pass.
            continue
        pos, norm, uv, tangent, tris = frame_vertices(pos, norm, packed_uv[index], tris, frames[index])
        channels = layout.get(index)
        mapped = []
        if isinstance(channels, tuple):
            for p, n, t, frame, group, faces in split_button(pos, norm, uv, tangent, tris, *channels):
                append(p, n, t, 201 + group, faces, frame)
            mapped.extend(channels)
        else:
            append(pos, norm, uv, 201 + channels if channels is not None else 0, tris, tangent)
            if channels is not None:
                mapped.append(channels)
        if slug == "artemis":
            for channel, p, n, t, faces in artemis_indicators(names, pos, uv, tris):
                append(p, n, t, 201 + channel, faces)
                mapped.append(channel)
        if mapped:
            reports.append({"source_path": "/".join(names), "channels": mapped})
        if names[-1] == "Screen":
            # The CAD screen is a shallow box. Overlay only its front rectangle.
            x0, y0, _ = pos.min(0)
            x1, y1, z = pos.max(0)
            z += 0.00012
            quad = np.array([[x0, y1, z], [x1, y1, z], [x0, y0, z], [x1, y0, z]])
            append(
                quad,
                np.tile([0, 0, 1], (4, 1)),
                [[0, 0], [1, 0], [0, 1], [1, 1]],
                200,
                np.array([[0, 2, 1], [1, 2, 3]]),
            )
    verts = np.concatenate(vertices)
    inds = np.concatenate(indices)
    if not np.isfinite(verts).all() or not np.allclose(np.linalg.norm(verts[:, 3:6], axis=1), 1, atol=0.001):
        raise ValueError("Non-finite vertices or invalid normals")
    if inds.max() >= len(verts) or np.min(verts[:, 6:8]) < 0 or np.max(verts[:, 6:8]) > 1:
        raise ValueError("Invalid texture coordinates or indices")
    channels = [c for entry in reports for c in entry["channels"]]
    if sorted(channels) != list(range(74 if slug == "artemis" else 45)):
        raise ValueError(f"Missing or duplicated channels for {slug}: {channels}")
    output.mkdir(parents=True, exist_ok=True)
    target = output / f"{slug}.agm"
    levels = mip_chains(atlas, material_atlas)
    albedo_chain = b"".join(bc7(albedo) for albedo, _ in levels)
    material_chain = b"".join(bc7(surface) for _, surface in levels)
    with target.open("wb") as dest:
        dest.write(struct.pack("<8s6I", b"AGMESH1\0", 8, len(verts), len(inds), *atlas.size, 0))
        # Version 8 extension: mip count, DXGI formats and byte sizes of both chains.
        dest.write(struct.pack("<8I", len(levels), BC7_UNORM_SRGB, BC7_UNORM,
                               len(albedo_chain), len(material_chain), 0, 0, 0))
        dest.write(verts.tobytes())
        dest.write(inds.tobytes())
        dest.write(np.concatenate(tangent_streams).tobytes())
        dest.write(albedo_chain)
        dest.write(material_chain)
    report = {
        "format": "AGMESH1",
        "version": 8,
        "tangent_stride": 16,
        "vertex_stride": 36,
        "file": target.name,
        "source": path.name,
        "source_package": "GSI_3D_Package.zip",
        "source_origin": "Gomez Sim Industries realtime model package supplied by the project owner",
        "source_relative_path": "/".join(path.parts[-4:]),
        "source_lod": lod,
        "texture_policy": f"Supplier texel density, capped at {FRONT_TEXELS_PER_MM} texels/mm on driver-facing parts and {REAR_TEXELS_PER_MM} texels/mm behind the faceplate; light-emitting controls are never reduced. The baked fallback under the live dashboard keeps 0.34x.",
        "texture_compression": {
            "albedo_ao": "BC7_UNORM_SRGB",
            "normal_roughness_metal": "BC7_UNORM",
            "mip_levels": len(levels),
            "mips": "Filtered offline: linear-light albedo, vector-averaged normals, roughness widened by the lost normal variance",
            **packing,
        },
        "draw_order": "Parts front to back along the driver's view; triangles ordered for the vertex cache",
        "source_units": "m",
        "source_axes": "glTF Y up, +Z toward driver; source shaft origin retained",
        "source_texture_images": [image["name"] for image in glb.doc["images"]],
        "omitted_meshes": ["Screen_Glass_Flat"] if slug == "artemis" else [],
        "glass_bezel": "CAD bevel rendered as polished black glass; transparent centre omitted for dashboard"
        if slug == "artemis"
        else None,
        "normal_frame": "Blender MikkTSpace, per corner, with glTF UV V flipped for the OpenGL normal texture",
        "production_inputs": f"LOD{lod} exterior meshes and their matching embedded maps.",
        "source_width_m": width,
        "width_m": width,
        "source_triangles": source_triangles,
        "source_materials": [m["name"] for m in glb.doc["materials"]],
        "textures": [
            {
                "format": "BC7_UNORM_SRGB",
                "rgb": "sRGB base color with authored emissive ink",
                "a": "linear ambient occlusion",
            },
            {
                "format": "BC7_UNORM",
                "rg": "OpenGL tangent-space normal XY; Z reconstructed from the unit hemisphere",
                "b": "linear roughness",
                "a": "linear metalness",
            },
        ],
        "kind": 7 if slug == "artemis" else 8,
        "normalized_bounds": [verts[:, :3].min(0).tolist(), verts[:, :3].max(0).tolist()],
        "vertices": len(verts),
        "indices": len(inds),
        "triangles": len(inds) // 3,
        "atlas": list(atlas.size),
        "bytes": target.stat().st_size,
        "source_sha256": hashlib.sha256(path.read_bytes()).hexdigest(),
        "sha256": hashlib.sha256(target.read_bytes()).hexdigest(),
        "screen": {"width_m": 0.0936, "height_m": 0.05511, "capture_size": [1024, 603]}
        if slug == "artemis"
        else None,
        "lighting_profile": "simOS Artemis blueprint (hardware unverified)"
        if slug == "artemis"
        else "Experimental X29+ virtual profile (hardware unverified)",
        "inferred_auxiliary_channels": [48, 49, 50] if slug == "artemis" else [],
        "mapped_groups": reports,
    }
    target.with_suffix(".conversion.json").write_text(json.dumps(report, indent=2) + "\n", encoding="utf-8")
    print(slug, report["triangles"], report["bytes"])


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("package", type=Path)
    parser.add_argument("--output", type=Path, default=Path("assets/wheels"))
    parser.add_argument("--blender", help="Blender executable used for MikkTSpace construction, or 'bpy' for the pip module")
    parser.add_argument("--lod", type=int, choices=(0, 1, 2), default=1, help="Supplier LOD used for geometry and normal maps")
    args = parser.parse_args()
    blender = (
        args.blender
        or shutil.which("blender")
        or next(Path(".cache/blender").glob("blender-*/blender.exe"), None)
    )
    if not blender:
        parser.error("Supply the Blender executable with --blender")
    for model, slug in [("Artemis", "artemis"), ("X29Plus", "x29-plus")]:
        source = args.package / f"GSI_{model}/3_Realtime/GLB/GSI_{model}_LOD{args.lod}.glb"
        cook(source, slug, args.output, blender, args.lod)
