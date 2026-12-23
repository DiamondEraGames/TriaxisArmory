# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""The character for the game engine: its meshes as one skinned mesh in the rest pose, a clean game skeleton, and its animation.

Everything is written in the character's own space (canonical space): the rig's ground point is the origin, +Z is up and
the character looks along -Y, in metres, whatever way the rig stands in the scene or whatever scale an importer gave it.

The skeleton. A game needs the bones the mesh hangs on, in body order. Rigs whose deform bones already are in order
(the Unreal Mannequin, Mixamo, a game export) keep exactly their own order. Control rigs (Auto-Rig Pro, Rigify) hang
their deform bones all over their controls: there the order comes from the body itself, each bone under the one that
ends where it starts (forearm after upper arm, hand after forearm), limbs under the nearest bone of the trunk. The
animation is written per frame as the bones really are, so controls, constraints and IK need nothing in Unreal.
"""

import os
import re

import bpy  # type: ignore
import numpy as np
from mathutils import Matrix, Vector  # type: ignore

from . import ckmesh, common, rig, sights

ROOT_BONE = "root"
MAX_INFLUENCES = 8
MIN_WEIGHT = 1.0e-3


class CharacterError(Exception):
    pass


def rigid(matrix):
    loc, rot, _scale = matrix.decompose()
    return Matrix.LocRotScale(loc, rot, Vector((1.0, 1.0, 1.0)))


def canonical(rig_obj, hand_r, hand_l, depsgraph=None):
    """World to canonical space: a rigid matrix."""
    world = sights.evaluated_world(rig_obj, depsgraph) if depsgraph is not None else rig_obj.matrix_world
    forward, up = rig.character_frame(rig_obj, hand_r, hand_l)
    right = forward.cross(up).normalized()
    # canonical axes: right = -X, forward = -Y, up = +Z
    basis = Matrix((-right, -forward, up)).transposed().to_4x4()
    return (Matrix.Translation(world.translation) @ basis).inverted()


# ---------------------------------------------------------------------------------------------------------------------
# The skeleton
# ---------------------------------------------------------------------------------------------------------------------
def unreal_bone_name(name):
    """hand.r -> hand_r: the names Unreal's own importer would make."""
    return re.sub(r"[^A-Za-z0-9_\-]+", "_", name).strip("_") or "bone"


_HIPS = ("root.x", "hips", "hip", "pelvis", "def-spine", "spine", "torso", "cog")


def _ancestor(bone, wanted):
    """(nearest wanted ancestor or None, how many other bones lie between)."""
    steps, parent = 0, bone.parent
    while parent is not None and parent.name not in wanted:
        parent = parent.parent
        steps += 1
    return parent, steps


def bone_order(rig_obj, wanted, unit):
    """{bone name: parent name or None} for the wanted deform bones. unit: 1.0 for a person-sized rig."""
    bones = rig_obj.data.bones
    own = {}
    clean = True
    for name in wanted:
        parent, steps = _ancestor(bones[name], wanted)
        own[name] = parent.name if parent is not None else None
        clean = clean and (steps == 0 or parent is None)
    tops = [n for n in wanted if own[n] is None]
    if clean and (len(tops) <= 1 or len(tops) <= 0.05 * len(wanted)):
        return own                                  # the rig's own order is a game skeleton's

    tolerance = 0.004 * unit
    parents = {}

    def under(name, top):
        while name is not None:
            if name == top:
                return True
            name = parents.get(name)
        return False

    heads = {n: bones[n].head_local for n in wanted}
    tails = {n: bones[n].tail_local for n in wanted}
    ordered = sorted(wanted, key=lambda n: (len(bones[n].parent_recursive), n))
    for name in ordered:                            # a bone goes under the one that ends where it starts
        best = None
        for other in ordered:
            if other == name:
                continue
            gap = (tails[other] - heads[name]).length
            if gap <= tolerance and not under(other, name):
                key = (0 if own[name] == other else 1, gap, other)
                if best is None or key < best:
                    best = key
        if best is not None:
            parents[name] = best[2]

    loose = [n for n in ordered if n not in parents]
    hips = min(loose or ordered, key=lambda n: (next((i for i, h in enumerate(_HIPS) if n.lower().startswith(h)), 99),
                                                -sum(1 for m in wanted if under(m, n)), n))
    attached = {n for n in wanted if under(n, hips)}

    def segment_gap(point, name):
        a, b = heads[name], tails[name]
        line = b - a
        t = 0.0 if line.length_squared < 1e-12 else max(0.0, min(1.0, (point - a).dot(line) / line.length_squared))
        return (point - (a + line * t)).length

    waiting = [n for n in loose if n != hips]
    while waiting:
        best = None
        for name in waiting:
            ancestor = own[name]
            if ancestor in attached:                # its own ancestor on the body: an eye under the head, a base finger
                key = (0, 0.0, name, ancestor)
                best = key if best is None or key < best else best
                continue
            other = min(attached, key=lambda n: (segment_gap(heads[name], n), n))
            key = (1, segment_gap(heads[name], other), name, other)
            best = key if best is None or key < best else best
        name, parent = best[2], best[3]
        parents[name] = parent
        attached |= {n for n in wanted if under(n, name)}
        waiting.remove(name)
    parents[hips] = None
    return parents


def _sorted_names(parents):
    """Parents before children; the order is stable."""
    children = {}
    for name, parent in parents.items():
        children.setdefault(parent, []).append(name)
    result, stack = [], sorted(children.get(None, []), reverse=True)
    while stack:
        name = stack.pop()
        result.append(name)
        stack.extend(sorted(children.get(name, []), reverse=True))
    return result


class Skeleton:
    """The exported bones: .bones [(Unreal name, Blender bone name or None, parent index)], parents first; the first is
    the root at the character's feet."""

    def __init__(self, rig_obj, weighted, keep, hand_r, hand_l):
        self.rig = rig_obj
        data = rig_obj.data.bones
        wanted = {b.name for b in data if b.use_deform} | set(weighted) | {k for k in keep if k in data}
        arm = _forearm_world(rig_obj, hand_r, hand_l)
        scale = max(rig_obj.matrix_world.to_scale())
        parents = bone_order(rig_obj, wanted, (arm / 0.27 if arm else 1.0) / max(scale, 1e-9))
        needed = set(weighted) | {k for k in keep if k in data}
        while True:                                 # deform bones no vertex uses and that lead to none are left out
            has_child = {p for p in parents.values() if p is not None}
            idle = [n for n in parents if n not in needed and n not in has_child]
            if not idle:
                break
            for name in idle:
                del parents[name]
        names = _sorted_names(parents)
        self.bones, index, taken = [], {}, set()
        top = [n for n in names if parents[n] is None]
        own_root = top[0] if len(top) == 1 and top[0].lower() == ROOT_BONE else None
        if own_root is None:
            self.bones.append((ROOT_BONE, None, -1))
            taken.add(ROOT_BONE)
        for name in names:
            unreal = base = unreal_bone_name(name)
            number = 2
            while unreal.lower() in taken:
                unreal = "{}_{}".format(base, number)
                number += 1
            taken.add(unreal.lower())
            parent = parents[name]
            index[name] = len(self.bones)
            self.bones.append((unreal, name, index[parent] if parent is not None else (-1 if own_root else 0)))
        self.index = index

    def name_of(self, blender_bone):
        return self.bones[self.index[blender_bone]][0] if blender_bone in self.index else ""

    def rest_matrices(self, to_canonical):
        world = to_canonical @ self.rig.matrix_world
        return [Matrix.Identity(4) if name is None else _unscaled(world @ self.rig.data.bones[name].matrix_local)
                for _unreal, name, _parent in self.bones]

    def pose_matrices(self, evaluated_rig, to_canonical):
        world = to_canonical @ evaluated_rig.matrix_world
        size = 1.0 / max(world.to_scale().x, 1e-9)
        shrink = Matrix.Diagonal((size, size, size, 1.0))
        pose = evaluated_rig.pose.bones
        return [Matrix.Identity(4) if name is None else world @ pose[name].matrix @ shrink
                for _unreal, name, _parent in self.bones]


def _unscaled(matrix):
    return rigid(matrix)


def _forearm_world(rig_obj, hand_r, hand_l):
    bone = rig_obj.data.bones.get(hand_r) or rig_obj.data.bones.get(hand_l)
    if bone is None:
        return None
    vector = rig._forearm(bone)
    return (rig_obj.matrix_world.to_3x3() @ vector).length if vector is not None else None


# ---------------------------------------------------------------------------------------------------------------------
# The mesh
# ---------------------------------------------------------------------------------------------------------------------
def _armature_modifier(obj, rig_obj):
    return next((m for m in obj.modifiers if m.type == "ARMATURE" and m.object == rig_obj and m.show_viewport), None)


def character_meshes(scene, rig_obj):
    """[(object, bone name or None)]: the shown meshes the rig moves: skinned ones, and ones hung on a bone."""
    layer = common.view_layer_of(scene)
    found = []
    for obj in scene.objects:
        if obj.type != "MESH" or obj.get(common.P_ROLE) is not None or not obj.visible_get(view_layer=layer) \
                or obj.display_type in ("WIRE", "BOUNDS") or not len(obj.data.polygons):
            continue
        if _armature_modifier(obj, rig_obj) is not None:
            found.append((obj, None))
        elif obj.parent == rig_obj and obj.parent_type == "BONE" and rig_obj.data.bones.get(obj.parent_bone):
            found.append((obj, obj.parent_bone))
        elif obj.parent == rig_obj and obj.parent_type == "ARMATURE":
            found.append((obj, None))
    return found


def _rest(rig_obj):
    class Rest:
        def __enter__(self):
            self.before = rig_obj.data.pose_position
            try:
                rig_obj.data.pose_position = "REST"
            except (AttributeError, RuntimeError) as error:
                raise CharacterError("{} cannot be read in its rest pose ({}).".format(rig_obj.name, error))

        def __exit__(self, *exc):
            rig_obj.data.pose_position = self.before
            return False
    return Rest()


def weighted_bones(meshes, rig_obj):
    """The bones the meshes' vertices really follow."""
    names = set()
    bones = rig_obj.data.bones
    for obj, bone in meshes:
        if bone is not None:
            names.add(bone)
            continue
        groups = {g.index: g.name for g in obj.vertex_groups if bones.get(g.name) is not None
                  and bones[g.name].use_deform}
        used = set()
        for vertex in obj.data.vertices:
            for entry in vertex.groups:
                if entry.weight > MIN_WEIGHT:
                    used.add(entry.group)
        names |= {groups[g] for g in used if g in groups}
    return names


def _mesh_arrays(obj, bone, depsgraph, rig_obj, skeleton, to_canonical, materials):
    evaluated = obj.evaluated_get(depsgraph)
    mesh = evaluated.to_mesh(preserve_all_data_layers=True, depsgraph=depsgraph)
    try:
        world = to_canonical @ evaluated.matrix_world
        count, loops, faces = len(mesh.vertices), len(mesh.loops), len(mesh.polygons)
        if not faces:
            return None
        part = {}
        co = np.empty(count * 3, np.float32)
        mesh.vertices.foreach_get("co", co)
        turn = np.array(world.to_3x3(), np.float64)
        part["positions"] = (co.reshape(-1, 3) @ turn.T + np.array(world.translation, np.float64)).astype(np.float32)
        corner = np.empty(loops, np.int32)
        mesh.loops.foreach_get("vertex_index", corner)
        sizes = np.empty(faces, np.int32)
        mesh.polygons.foreach_get("loop_total", sizes)
        slots = np.empty(faces, np.int32)
        mesh.polygons.foreach_get("material_index", slots)
        normals = np.empty(loops * 3, np.float32)
        mesh.corner_normals.foreach_get("vector", normals)
        cofactor = np.linalg.inv(turn).T
        normals = normals.reshape(-1, 3) @ cofactor.T
        normals /= np.maximum(np.linalg.norm(normals, axis=1, keepdims=True), 1e-12)
        flip = np.linalg.det(turn) < 0.0
        uv = None
        layer = next((l for l in mesh.uv_layers if l.active_render), mesh.uv_layers[0] if len(mesh.uv_layers) else None)
        if layer is not None:
            uv = np.empty(loops * 2, np.float32)
            layer.uv.foreach_get("vector", uv)
            uv = uv.reshape(-1, 2)
        if flip:                                   # a mirrored object: turn its faces round again
            starts = np.concatenate(([0], np.cumsum(sizes)[:-1]))
            order = np.arange(loops)
            for start, size in zip(starts, sizes):
                order[start:start + size] = order[start:start + size][::-1]
            corner, normals = corner[order], normals[order]
            uv = uv[order] if uv is not None else None
        part.update(corner_verts=corner, face_sizes=sizes, normals=normals.astype(np.float32), uv=uv)
        own = [s.material for s in evaluated.material_slots] or list(mesh.materials) or [None]
        table = np.array([materials.index_of(m) for m in own], np.int32)
        part["face_groups"] = table[np.clip(slots, 0, len(own) - 1)]

        root = 0
        if bone is not None:
            part["skin"] = [[(skeleton.index.get(bone, root), 1.0)]] * count
        else:
            names = {g.index: skeleton.index[g.name] for g in obj.vertex_groups if g.name in skeleton.index
                     and rig_obj.data.bones[g.name].use_deform}
            skin = []
            for vertex in mesh.vertices:
                entries = {}
                for entry in vertex.groups:
                    target = names.get(entry.group)
                    if target is not None and entry.weight > MIN_WEIGHT:
                        entries[target] = entries.get(target, 0.0) + entry.weight
                top = sorted(entries.items(), key=lambda e: (-e[1], e[0]))[:MAX_INFLUENCES]
                total = sum(w for _b, w in top)
                skin.append([(b, w / total) for b, w in top] if total > 0.0 else [(root, 1.0)])
            part["skin"] = skin
        return part
    finally:
        evaluated.to_mesh_clear()


def build_mesh(scene, rig_obj, meshes, skeleton, to_canonical, materials):
    """ckmesh.MeshData of the meshes together, in the rig's rest pose."""
    layer = common.view_layer_of(scene)
    parts = []
    with _rest(rig_obj):
        layer.update()
        depsgraph = layer.depsgraph
        for obj, bone in meshes:
            part = _mesh_arrays(obj, bone, depsgraph, rig_obj, skeleton, to_canonical, materials)
            if part is not None:
                parts.append(part)
    layer.update()
    if not parts:
        raise CharacterError("the character's meshes have no faces.")
    data = ckmesh.MeshData()
    first, corners, groups, counts, bones, weights = 0, [], [], [], [], []
    for part in parts:
        corners.append(part["corner_verts"] + first)
        first += len(part["positions"])
        for entries in part["skin"]:
            counts.append(len(entries))
            for index, weight in entries:
                bones.append(index)
                weights.append(weight)
    data.positions = np.concatenate([p["positions"] for p in parts])
    data.corner_verts = np.concatenate(corners).astype(np.int32)
    data.face_sizes = np.concatenate([p["face_sizes"] for p in parts])
    data.face_groups = np.concatenate([p["face_groups"] for p in parts])
    data.normals = np.concatenate([p["normals"] for p in parts])
    data.uvs = [np.concatenate([p["uv"] if p["uv"] is not None else np.zeros((len(p["corner_verts"]), 2), np.float32)
                                for p in parts])]
    data.groups = [{"slot": entry["name"], "material": "", "source": i} for i, entry in enumerate(materials.entries)]
    rest = skeleton.rest_matrices(to_canonical)
    data.bones = [{"name": name, "parent": parent, "matrix": [float(v) for row in matrix for v in row]}
                  for (name, _b, parent), matrix in zip(skeleton.bones, rest)]
    data.skin_counts = np.array(counts, np.int32)
    data.skin_bones = np.array(bones, np.int32)
    data.skin_weights = np.array(weights, np.float32)
    data.validate()
    return data


# ---------------------------------------------------------------------------------------------------------------------
# Materials
# ---------------------------------------------------------------------------------------------------------------------
class Materials:
    """The character's materials and their images, for the engine: what each Principled BSDF input reads. copies: the
    image files it takes as they are (the others become PNGs)."""

    def __init__(self, folder, copies=(".png", ".jpg", ".jpeg", ".tga")):
        self.folder, self.copies = folder, copies
        self.entries = []
        self._index = {}
        self._images = {}

    def index_of(self, material):
        key = material.name if material is not None else ""
        if key not in self._index:
            self._index[key] = len(self.entries)
            self.entries.append(self._entry(material))
        return self._index[key]

    def _entry(self, material):
        entry = {"name": unreal_bone_name(material.name) if material is not None else "Material",
                 "unreal": material.get(common.P_UE_MATERIAL, "") if material is not None else "",
                 "base_color": [0.6, 0.6, 0.6, 1.0], "roughness": 0.6, "metallic": 0.0, "textures": {},
                 "blend_mode": "opaque", "two_sided": False}
        if material is None:
            return entry
        entry["base_color"] = [float(v) for v in material.diffuse_color]
        tree = material.node_tree
        node = _principled(tree) if tree is not None else None
        if node is None:
            return entry
        for kind, names, scalar in (("base_color", ("Base Color",), False), ("roughness", ("Roughness",), True),
                                    ("metallic", ("Metallic",), True), ("alpha", ("Alpha",), True),
                                    ("emissive", ("Emission Color", "Emission"), False)):
            socket = next((node.inputs[n] for n in names if n in node.inputs), None)
            if socket is None:
                continue
            found = _image_of(socket)
            if found is not None:
                texture = self._texture(found[0], kind)
                if texture:
                    entry["textures"][kind] = dict(texture, channel=found[1], invert=found[2])
                    continue
            value = socket.default_value
            if not socket.is_linked:
                entry[kind] = float(value) if scalar else [float(v) for v in value]
        if "Emission Strength" in node.inputs and not node.inputs["Emission Strength"].is_linked:
            entry["emissive_strength"] = float(node.inputs["Emission Strength"].default_value)
        normal = node.inputs.get("Normal")
        if normal is not None and normal.is_linked:
            image, flipped = _normal_image(normal)
            if image is not None:
                texture = self._texture(image, "normal")
                if texture:
                    entry["textures"]["normal"] = dict(texture, directx=flipped)
        see_through = getattr(material, "surface_render_method", "") == "BLENDED"
        if "alpha" in entry["textures"]:
            entry["blend_mode"] = "translucent" if see_through else "masked"
        elif entry.get("alpha", 1.0) < 0.99:
            entry["blend_mode"] = "translucent"
        # Blender draws both sides unless told not to, so that says little: only cut-out and see-through surfaces keep it.
        entry["two_sided"] = entry["blend_mode"] != "opaque" and not material.use_backface_culling
        return entry

    def _texture(self, image, kind):
        """The image as a file in the export folder (once per image)."""
        if image is None or (image.source not in ("FILE", "GENERATED", "TILED") and not image.has_data):
            return None
        key = image.name_full
        if key not in self._images:
            self._images[key] = self._write(image)
        written = self._images[key]
        return {"file": written, "srgb": image.colorspace_settings.name.lower().startswith("srgb")
                or kind in ("base_color", "emissive")} if written else None

    def _write(self, image):
        import shutil
        stem = common.safe_file_name(os.path.splitext(image.name)[0]) or "Image"
        name, number = stem, 2
        taken = {os.path.splitext(v)[0].lower() for v in self._images.values() if v}
        while name.lower() in taken:
            name = "{}_{}".format(stem, number)
            number += 1
        source = bpy.path.abspath(image.filepath, library=image.library) if image.filepath else ""
        extension = os.path.splitext(source)[1].lower()
        os.makedirs(self.folder, exist_ok=True)
        if source and os.path.isfile(source) and not image.is_dirty and extension in self.copies:
            shutil.copyfile(source, os.path.join(self.folder, name + extension))
            return name + extension
        if not image.has_data and not image.packed_file and not (source and os.path.isfile(source)):
            return None
        copy = image.copy()
        try:
            copy.filepath_raw = os.path.join(self.folder, name + ".png")
            copy.file_format = "PNG"
            copy.save()
            return name + ".png"
        except RuntimeError as error:
            common.log("could not write the texture {}: {}".format(image.name, error))
            return None
        finally:
            bpy.data.images.remove(copy)


def _principled(tree):
    output = next((n for n in tree.nodes if n.type == "OUTPUT_MATERIAL" and n.is_active_output),
                  next((n for n in tree.nodes if n.type == "OUTPUT_MATERIAL"), None))
    seen, stack = set(), [output] if output is not None else []
    while stack:
        node = stack.pop()
        if node is None or node.name in seen:
            continue
        seen.add(node.name)
        if node.type == "BSDF_PRINCIPLED":
            return node
        for socket in node.inputs:
            if socket.is_linked and socket.type == "SHADER":
                stack.append(socket.links[0].from_node)
    return next((n for n in tree.nodes if n.type == "BSDF_PRINCIPLED"), None)


_CHANNELS = {"red": "r", "r": "r", "x": "r", "green": "g", "g": "g", "y": "g", "blue": "b", "b": "b", "z": "b",
             "alpha": "a"}


def _image_of(socket, depth=0):
    """(image, channel, inverted) an input reads through the usual nodes (separate, invert, ramps, math), or None."""
    if not socket.is_linked or depth > 12:
        return None
    link = socket.links[0]
    node, out = link.from_node, link.from_socket
    if node.type == "TEX_IMAGE":
        return (node.image, "a" if out.name == "Alpha" else "rgb", False) if node.image is not None else None
    if node.type in ("SEPARATE_COLOR", "SEPRGB", "SEPXYZ"):
        found = _image_of(node.inputs[0], depth + 1)
        return (found[0], _CHANNELS.get(out.name.lower(), "r"), found[2]) if found else None
    if node.type == "INVERT":
        found = _image_of(node.inputs["Color"], depth + 1)
        return (found[0], found[1], not found[2]) if found else None
    if node.type == "MATH" and node.operation == "SUBTRACT" and not node.inputs[0].is_linked \
            and abs(node.inputs[0].default_value - 1.0) < 1e-4:
        found = _image_of(node.inputs[1], depth + 1)
        return (found[0], found[1], not found[2]) if found else None
    if node.type == "REROUTE":
        return _image_of(node.inputs[0], depth + 1)
    best = None                                     # mixes, ramps, curves, groups: the first image that comes in
    for entry in node.inputs:
        if entry.is_linked and entry.name.lower() not in ("fac", "factor", "vector"):
            best = _image_of(entry, depth + 1)
            if best is not None:
                break
    return best


def _normal_image(socket, depth=0):
    """(image, True when its green channel is turned round for Blender: a DirectX map) behind a normal input."""
    if not socket.is_linked or depth > 12:
        return None, False
    node = socket.links[0].from_node
    if node.type == "TEX_IMAGE":
        return node.image, False
    if node.type in ("COMBINE_COLOR", "COMBRGB", "COMBXYZ"):
        found = _image_of(node.inputs[1])
        return (found[0], found[2]) if found else (None, False)
    if node.type == "CURVE_RGB":                    # the other usual way to turn the green channel round
        image, flipped = _normal_image(node.inputs["Color"], depth + 1)
        points = node.mapping.curves[1].points
        return image, flipped != (points[0].location[1] > points[-1].location[1])
    for name in ("Color", "Normal", "A", "Height"):
        if name in node.inputs and node.inputs[name].is_linked:
            image, flipped = _normal_image(node.inputs[name], depth + 1)
            if image is not None:
                return image, flipped
    for entry in node.inputs:
        if entry.is_linked:
            image, flipped = _normal_image(entry, depth + 1)
            if image is not None:
                return image, flipped
    return None, False
