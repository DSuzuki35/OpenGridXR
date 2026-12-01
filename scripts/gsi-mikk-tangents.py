"""Headless Blender helper for the GSI offline cooker. Arguments follow Blender's --."""

import sys

import bpy
import numpy as np


def calculate(source_path, output_path):
    tangent_streams = {}
    with np.load(source_path) as arrays:
        for index in range(int(arrays["parts"])):
            pos = arrays[f"p{index}"]
            normal = arrays[f"n{index}"]
            uv = arrays[f"u{index}"]
            faces = arrays[f"i{index}"]
            mesh = bpy.data.meshes.new("GSI source part")
            try:
                mesh.vertices.add(len(pos))
                mesh.vertices.foreach_set("co", pos.ravel())
                mesh.loops.add(faces.size)
                mesh.loops.foreach_set("vertex_index", faces.ravel())
                mesh.polygons.add(len(faces))
                mesh.polygons.foreach_set("loop_start", np.arange(0, faces.size, 3, dtype=np.int32))
                mesh.polygons.foreach_set("use_smooth", np.ones(len(faces), dtype=np.bool_))
                mesh.update(calc_edges=True)
                mesh.normals_split_custom_set_from_vertices(normal.tolist())
                uv_layer = mesh.uv_layers.new(name="UVMap")
                # Blender's glTF importer converts top-left glTF UVs to bottom-left
                # Blender UVs before constructing the OpenGL normal-map tangent frame.
                corner_uv = uv[faces.ravel()].copy()
                corner_uv[:, 1] = 1 - corner_uv[:, 1]
                uv_layer.uv.foreach_set("vector", corner_uv.ravel())
                mesh.calc_tangents(uvmap=uv_layer.name)
                tangent = np.empty((faces.size, 3), dtype=np.float32)
                sign = np.empty(faces.size, dtype=np.float32)
                mesh.loops.foreach_get("tangent", tangent.ravel())
                mesh.loops.foreach_get("bitangent_sign", sign)
                tangent_streams[str(index)] = np.column_stack((tangent, sign)).reshape(-1, 3, 4)
            finally:
                bpy.data.meshes.remove(mesh)
    np.savez(output_path, **tangent_streams)


if __name__ == "__main__":
    calculate(*sys.argv[sys.argv.index("--") + 1 :])
