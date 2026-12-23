# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""The .ckmesh file Unreal writes for TriaxisArmory (version 2 adds skin weights).

    b"CKBM" | uint32 version | uint32 header bytes | header (UTF-8 JSON) | blocks in the header's "blocks" order

Every block is a little-endian array of "count" f32 or i32 scalars. The data is in Blender's space (right-handed, Z up,
metres); Unreal converts on its side: a point (x, y, z) in Unreal cm is (x, -y, z) * 0.01 here, a UV (u, v) is
(u, 1 - v). Faces keep their corner order (the Y flip does not mirror the model).

Blocks: positions (V*3), face_sizes (F), corner_verts (C), face_groups (F), normals (C*3), uv<k> (C*2 each),
colors (C*4, linear, optional), hard_edges (H*2 vertex pairs, optional).
Version 2 (skinned meshes): skin_counts (V: influences per vertex), skin_bones (N: bone index per influence, in vertex
order), skin_weights (N: weight per influence, 0..1). The header's "bones" lists the skeleton: name, parent index (-1 for
a root) and "matrix", the bone's bind pose in the mesh's space as a row-major 4x4 (metres, Blender axes, the bone's own
axes as Blender draws bones: Y along the bone).
"""

import json
import os
import struct

import numpy as np

MAGIC = b"CKBM"
VERSIONS = (1, 2)


class MeshData:
    """A mesh in Blender's space: faces of any size, attributes per face corner, optional skin."""

    def __init__(self):
        self.positions = np.zeros((0, 3), np.float32)
        self.face_sizes = np.zeros(0, np.int32)
        self.corner_verts = np.zeros(0, np.int32)
        self.face_groups = np.zeros(0, np.int32)
        self.normals = np.zeros((0, 3), np.float32)
        self.uvs = []            # one (C, 2) float32 array per UV channel
        self.colors = None       # (C, 4) float32, linear, or None
        self.hard_edges = None   # (H, 2) int32 or None
        self.groups = []         # [{"slot": str, "material": str, "source": int}]
        self.bones = []          # [{"name": str, "parent": int, "matrix": [16 floats]}]
        self.skin_counts = None  # (V,) int32 or None
        self.skin_bones = None   # (N,) int32
        self.skin_weights = None  # (N,) float32
        self.dropped_faces = 0
        self.header = {}

    @property
    def num_corners(self):
        return int(len(self.corner_verts))

    @property
    def skinned(self):
        return bool(self.bones) and self.skin_counts is not None

    def validate(self):
        nv, nc, nf = len(self.positions), self.num_corners, len(self.face_sizes)
        if len(self.face_groups) != nf:
            raise ValueError("{} face groups for {} faces".format(len(self.face_groups), nf))
        if nf and int(self.face_sizes.min()) < 3:
            raise ValueError("a face with fewer than 3 corners")
        if int(self.face_sizes.sum()) != nc:
            raise ValueError("face sizes add up to {}, {} corners".format(int(self.face_sizes.sum()), nc))
        if nc and (int(self.corner_verts.min()) < 0 or int(self.corner_verts.max()) >= nv):
            raise ValueError("a corner uses a vertex out of range")
        if nf and (int(self.face_groups.min()) < 0 or int(self.face_groups.max()) >= len(self.groups)):
            raise ValueError("a face uses a material group out of range")
        if len(self.normals) != nc:
            raise ValueError("{} normals for {} corners".format(len(self.normals), nc))
        for k, uv in enumerate(self.uvs):
            if len(uv) != nc:
                raise ValueError("UV channel {} has {} values for {} corners".format(k, len(uv), nc))
        if self.colors is not None and len(self.colors) != nc:
            raise ValueError("{} colors for {} corners".format(len(self.colors), nc))
        if self.skin_counts is not None:
            if len(self.skin_counts) != nv:
                raise ValueError("{} skin counts for {} vertices".format(len(self.skin_counts), nv))
            total = int(self.skin_counts.sum())
            if self.skin_bones is None or self.skin_weights is None or len(self.skin_bones) != total \
                    or len(self.skin_weights) != total:
                raise ValueError("skin blocks do not add up to {} influences".format(total))
            if total and (int(self.skin_bones.min()) < 0 or int(self.skin_bones.max()) >= len(self.bones)):
                raise ValueError("an influence uses a bone out of range")
        for index, bone in enumerate(self.bones):
            parent = int(bone.get("parent", -1))
            if parent >= index or parent < -1:
                raise ValueError("bone {} ({}) has parent {}: parents come first".format(index, bone.get("name"), parent))
            if len(bone.get("matrix", [])) != 16:
                raise ValueError("bone {} has no 4x4 matrix".format(bone.get("name")))


def read(path):
    with open(path, "rb") as handle:
        data = handle.read()
    name = os.path.basename(path)
    if data[:4] != MAGIC:
        raise ValueError("{} is not a .ckmesh file (damaged or incomplete: export again)".format(name))
    if len(data) < 12:
        raise ValueError("{} is incomplete ({} bytes): export again".format(name, len(data)))
    version, header_bytes = struct.unpack_from("<II", data, 4)
    if version not in VERSIONS:
        raise ValueError("{}: version {}, this add-on reads {}".format(path, version, ", ".join(map(str, VERSIONS))))
    if 12 + header_bytes > len(data):
        raise ValueError("{} is incomplete (its header runs past the end): export again".format(name))
    try:
        header = json.loads(data[12:12 + header_bytes].decode("utf-8"))
        blocks = header["blocks"]
    except (ValueError, KeyError, TypeError) as error:
        raise ValueError("{} is damaged (unreadable header: {}): export again".format(name, error))
    mesh = MeshData()
    mesh.header = header
    mesh.groups = list(header.get("groups", []))
    mesh.bones = list(header.get("bones", []))
    mesh.dropped_faces = int(header.get("dropped_faces", 0))
    offset = 12 + header_bytes
    uvs = {}
    for block in blocks:
        name, count = block["name"], int(block["count"])
        dtype = np.dtype("<f4") if block["type"] == "f32" else np.dtype("<i4")
        if offset + count * 4 > len(data):
            raise ValueError("{}: block {} runs past the end".format(path, name))
        array = np.frombuffer(data, dtype=dtype, count=count, offset=offset).copy()
        offset += count * 4
        if name == "positions":
            mesh.positions = array.reshape(-1, 3)
        elif name == "face_sizes":
            mesh.face_sizes = array
        elif name == "corner_verts":
            mesh.corner_verts = array
        elif name == "face_groups":
            mesh.face_groups = array
        elif name == "normals":
            mesh.normals = array.reshape(-1, 3)
        elif name.startswith("uv") and name[2:].isdigit():
            uvs[int(name[2:])] = array.reshape(-1, 2)
        elif name == "colors":
            mesh.colors = array.reshape(-1, 4)
        elif name == "hard_edges":
            mesh.hard_edges = array.reshape(-1, 2)
        elif name == "skin_counts":
            mesh.skin_counts = array
        elif name == "skin_bones":
            mesh.skin_bones = array
        elif name == "skin_weights":
            mesh.skin_weights = array
        # unknown blocks are skipped (a newer exporter may add some)
    mesh.uvs = [uvs[k] for k in sorted(uvs)]
    mesh.validate()
    return mesh


def write(path, mesh):
    """Writes MeshData (version 2 when it has a skin, else 1). Used by the tests and the self check."""
    mesh.validate()
    blocks = [
        ("positions", "f32", mesh.positions),
        ("face_sizes", "i32", mesh.face_sizes),
        ("corner_verts", "i32", mesh.corner_verts),
        ("face_groups", "i32", mesh.face_groups),
        ("normals", "f32", mesh.normals),
    ]
    for k, uv in enumerate(mesh.uvs):
        blocks.append(("uv{}".format(k), "f32", uv))
    if mesh.colors is not None:
        blocks.append(("colors", "f32", mesh.colors))
    if mesh.hard_edges is not None and len(mesh.hard_edges):
        blocks.append(("hard_edges", "i32", mesh.hard_edges))
    version = 1
    if mesh.skinned:
        version = 2
        blocks.append(("skin_counts", "i32", mesh.skin_counts))
        blocks.append(("skin_bones", "i32", mesh.skin_bones))
        blocks.append(("skin_weights", "f32", mesh.skin_weights))
    header = {
        "format": "ckmesh",
        "version": version,
        "space": "blender",
        "units": "m",
        "vertices": int(len(mesh.positions)),
        "faces": int(len(mesh.face_sizes)),
        "corners": mesh.num_corners,
        "uv_channels": len(mesh.uvs),
        "has_colors": mesh.colors is not None,
        "dropped_faces": int(mesh.dropped_faces),
        "groups": mesh.groups,
        "blocks": [{"name": n, "type": t, "count": int(np.asarray(a).size)} for n, t, a in blocks],
    }
    if mesh.bones:
        header["bones"] = mesh.bones
    header_bytes = json.dumps(header, separators=(",", ":")).encode("utf-8")
    temp = path + ".tmp"
    with open(temp, "wb") as handle:
        handle.write(MAGIC)
        handle.write(struct.pack("<II", version, len(header_bytes)))
        handle.write(header_bytes)
        for _name, kind, array in blocks:
            handle.write(np.ascontiguousarray(array, dtype="<f4" if kind == "f32" else "<i4").tobytes())
    os.replace(temp, path)
