# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Imports an Unreal export (manifest.json + .ckmesh files + textures) into the open .blend.

Weapons: each one at the origin, parented to the weapon control, with its own action (no keyframes). A weapon with
bones comes as an armature (the Unreal skeleton, bind pose) with its mesh skinned to it; a static mesh comes as a mesh.
Its Unreal sockets come as small arrows. "_Glass"-style companion meshes ride on the weapon.
Attachments: one library entry per asset, and a copy on every weapon (sharing the mesh), placed by kind around it.
Exporting the same asset again updates it in place: placements, actions and toggles stay.
"""

import json
import os
import time
import zlib

import bpy  # type: ignore
import numpy as np
from mathutils import Matrix, Vector  # type: ignore

from . import armory, ckmesh, common, layout, materials, state

MATRIX_TOLERANCE = 1.0e-4


class ImportError_(Exception):
    pass


# ---------------------------------------------------------------------------------------------------------------------
# Meshes and armatures
# ---------------------------------------------------------------------------------------------------------------------
def fill_mesh(mesh, data):
    """Fills a Blender mesh (emptied first) from ckmesh.MeshData: faces, smooth shading, custom normals, UVs, colors and
    sharp edges. Every object using the mesh changes with it."""
    mesh.clear_geometry()
    for layer in list(mesh.uv_layers):
        mesh.uv_layers.remove(layer)
    for attribute in list(mesh.color_attributes):
        mesh.color_attributes.remove(attribute)
    nv, nf, nc = len(data.positions), len(data.face_sizes), data.num_corners
    mesh.vertices.add(nv)
    mesh.vertices.foreach_set("co", np.ascontiguousarray(data.positions, np.float32).ravel())
    mesh.loops.add(nc)
    mesh.loops.foreach_set("vertex_index", np.ascontiguousarray(data.corner_verts, np.int32))
    mesh.polygons.add(nf)
    starts = np.zeros(nf, np.int32)
    if nf > 1:
        starts[1:] = np.cumsum(data.face_sizes, dtype=np.int64)[:-1]
    mesh.polygons.foreach_set("loop_start", starts)
    try:
        mesh.polygons.foreach_set("loop_total", np.ascontiguousarray(data.face_sizes, np.int32))
    except (AttributeError, TypeError, RuntimeError):
        pass  # derived from loop_start in newer Blender
    mesh.update(calc_edges=True)
    if nf:
        mesh.polygons.foreach_set("material_index", np.ascontiguousarray(data.face_groups, np.int32))
        mesh.polygons.foreach_set("use_smooth", np.ones(nf, dtype=bool))
    for k, uv in enumerate(data.uvs):
        layer = mesh.uv_layers.new(name="UVMap" if k == 0 else "UV{}".format(k))
        layer.uv.foreach_set("vector", np.ascontiguousarray(uv, np.float32).ravel())
    if data.colors is not None:
        colors = mesh.color_attributes.new("Color", "FLOAT_COLOR", "CORNER")
        colors.data.foreach_set("color", np.ascontiguousarray(data.colors, np.float32).ravel())
        mesh.color_attributes.active_color = colors
    if data.hard_edges is not None and len(data.hard_edges) and len(mesh.edges):
        edge_verts = np.empty(len(mesh.edges) * 2, np.int32)
        mesh.edges.foreach_get("vertices", edge_verts)
        edge_verts = edge_verts.reshape(-1, 2).astype(np.int64)
        hard = np.asarray(data.hard_edges, np.int64)
        keys = np.minimum(edge_verts[:, 0], edge_verts[:, 1]) * nv + np.maximum(edge_verts[:, 0], edge_verts[:, 1])
        hard_keys = np.minimum(hard[:, 0], hard[:, 1]) * nv + np.maximum(hard[:, 0], hard[:, 1])
        sharp = np.isin(keys, hard_keys)
        attribute = mesh.attributes.get("sharp_edge") or mesh.attributes.new("sharp_edge", "BOOLEAN", "EDGE")
        attribute.data.foreach_set("value", sharp)
    if nc:
        mesh.normals_split_custom_set(np.ascontiguousarray(data.normals, np.float32).reshape(-1, 3))
    mesh.update()
    return mesh


def set_materials(mesh, groups_entries, export_dir, cache):
    """Slot i = Unreal section i. Blender's materials.clear() resets every face's slot, so the faces' slots are kept
    across the rebuild."""
    count = len(mesh.polygons)
    slots = np.zeros(count, np.int32)
    if count:
        mesh.polygons.foreach_get("material_index", slots)
    mesh.materials.clear()
    for entry in groups_entries:
        mesh.materials.append(materials.build_material(entry, export_dir, cache))
    if count:
        mesh.polygons.foreach_set("material_index", slots)
        mesh.update()


BONE_NAME_BYTES = 63   # Blender keeps 63 bytes of a bone or vertex group name


def bone_name(name):
    """The Blender name of an Unreal bone: the same, or for a longer name a cut one ending in its CRC (stable, unique),
    so bones, vertex groups and sockets agree and a re-export finds the bone again."""
    raw = name.encode("utf-8")
    if len(raw) <= BONE_NAME_BYTES:
        return name
    tag = "~{:08x}".format(zlib.crc32(raw))
    return raw[:BONE_NAME_BYTES - len(tag)].decode("utf-8", "ignore") + tag


def skin(obj, data):
    """Vertex groups (one per bone) with the export's weights; equal weights of a bone go in one call."""
    for group in list(obj.vertex_groups):
        obj.vertex_groups.remove(group)
    if not data.skinned:
        return
    groups = [obj.vertex_groups.new(name=bone_name(b["name"])) for b in data.bones]
    counts = np.asarray(data.skin_counts, np.int64)
    vertex_of = np.repeat(np.arange(len(counts)), counts)
    bones = np.asarray(data.skin_bones, np.int64)
    weights = np.round(np.asarray(data.skin_weights, np.float64), 5)
    keep = weights > 0.0
    vertex_of, bones, weights = vertex_of[keep], bones[keep], weights[keep]
    if not len(bones):
        return
    order = np.lexsort((weights, bones))
    vertex_of, bones, weights = vertex_of[order], bones[order], weights[order]
    change = np.flatnonzero((np.diff(bones) != 0) | (np.diff(weights) != 0)) + 1
    starts = np.concatenate(([0], change))
    ends = np.concatenate((change, [len(bones)]))
    for start, end in zip(starts, ends):
        groups[int(bones[start])].add(vertex_of[start:end].tolist(), float(weights[start]), "REPLACE")


def _bone_length(data, index, default):
    """Distance to the first child that lies along the bone (visual only), else the default."""
    m = data.bones[index]["matrix"]
    head = Vector((m[3], m[7], m[11]))
    axis = Vector((m[1], m[5], m[9])).normalized()
    best = None
    for child in data.bones:
        if int(child.get("parent", -1)) != index:
            continue
        c = child["matrix"]
        offset = Vector((c[3], c[7], c[11])) - head
        if offset.length > 0.002 and offset.normalized().dot(axis) > 0.9:
            best = offset.length if best is None else min(best, offset.length)
    return best if best is not None else default


def build_bones(scene, armature_obj, data):
    """Makes (or updates by name) the armature's bones from the export's skeleton (bind pose)."""
    extent = float(np.ptp(data.positions, axis=0).max()) if len(data.positions) else 0.2
    default = max(0.01, 0.04 * extent)
    with armory._edit_mode(scene, armature_obj):
        edit_bones = armature_obj.data.edit_bones
        made = []
        for index, entry in enumerate(data.bones):
            name = bone_name(entry["name"])
            bone = edit_bones.get(name) or edit_bones.new(name)
            m = entry["matrix"]
            matrix = Matrix((m[0:4], m[4:8], m[8:12], m[12:16]))
            length = _bone_length(data, index, default)
            bone.head = (0.0, 0.0, 0.0)
            bone.tail = (0.0, length, 0.0)
            bone.roll = 0.0
            bone.matrix = matrix
            made.append(bone)
        for index, entry in enumerate(data.bones):
            parent = int(entry.get("parent", -1))
            made[index].parent = made[parent] if parent >= 0 else None
            made[index].use_connect = False


# ---------------------------------------------------------------------------------------------------------------------
# Helpers
# ---------------------------------------------------------------------------------------------------------------------
def _positions(mesh):
    co = np.empty(len(mesh.vertices) * 3, np.float32)
    mesh.vertices.foreach_get("co", co)
    return co.reshape(-1, 3)


def _flat(matrix):
    return [float(matrix[r][c]) for r in range(4) for c in range(4)]


def _matrix(values):
    return Matrix((values[0:4], values[4:8], values[8:12], values[12:16]))


def _unique_object_name(base):
    if bpy.data.objects.get(base) is None:
        return base
    index = 2
    while bpy.data.objects.get("{} {}".format(base, index)) is not None:
        index += 1
    return "{} {}".format(base, index)


def _weapon_name(st, item):
    base = common.display_name(item.get("asset_name", "Weapon"))
    taken = {w.name for w in st.weapons}
    name = base if base not in taken else item.get("asset_name", base)
    index = 2
    candidate = name
    while candidate in taken:
        candidate = "{} {}".format(name, index)
        index += 1
    return candidate


_GRIP_SOCKETS = ("grip", "grip_r", "gripr", "hand_r", "handr", "righthand", "right_hand", "rhand", "handgrip",
                 "hand_grip")


def _grip_point(sockets):
    for socket in sockets or []:
        if socket.get("name", "").lower() in _GRIP_SOCKETS and len(socket.get("matrix", [])) == 16:
            m = socket["matrix"]
            return Vector((m[3], m[7], m[11]))
    return Vector((0.0, 0.0, 0.0))


def _root_bone(armature_obj):
    roots = [b.name for b in armature_obj.data.bones if b.parent is None]
    return roots[0] if roots else None


def _rehang_bone_children(armature_obj):
    """After the bones were rebuilt: the attachment copies hung on a bone keep sitting at their matrix_basis in the
    armature's rest space (their parent inverse follows the bone's new rest tail, which moves with its length)."""
    for child in armature_obj.children:
        if child.parent_type == "BONE" and child.get(common.P_ROLE) == "attachment" \
                and armature_obj.data.bones.get(child.parent_bone) is not None:
            child.matrix_parent_inverse = armory.bone_rest_tail(armature_obj, child.parent_bone).inverted()


def _hang_on_weapon(obj, weapon_root, basis):
    """Parents an attachment copy or socket to its weapon: the root bone of an armature (so it follows it), else the
    weapon's mesh object."""
    if weapon_root.type == "ARMATURE":
        bone = _root_bone(weapon_root)
        if bone:
            armory.parent_to_bone(obj, weapon_root, bone, basis)
            return
    armory.parent_to_object(obj, weapon_root, basis)


# ---------------------------------------------------------------------------------------------------------------------
# Weapons
# ---------------------------------------------------------------------------------------------------------------------
def _make_part_object(scene, name, mesh, armature_obj, role, uid, collection):
    obj = bpy.data.objects.new(_unique_object_name(name), mesh)
    obj[common.P_ROLE] = role
    obj[common.P_WEAPON] = uid
    common.link_only(obj, collection)
    if armature_obj is not None:
        armory.parent_to_object(obj, armature_obj)
        modifier = obj.modifiers.new("Armature", "ARMATURE")
        modifier.object = armature_obj
    return obj


def _sockets(scene, weapon, item, root):
    """Small arrows for the weapon's Unreal sockets (replaced on every import)."""
    for obj in list(armory.armory_objects(scene)):
        if obj.get(common.P_ROLE) == "socket" and obj.get(common.P_WEAPON) == weapon.uid:
            bpy.data.objects.remove(obj, do_unlink=True)
    collection = common.sockets_collection(scene)
    size = 0.02
    for socket in item.get("sockets", []):
        matrix = socket.get("matrix")
        if not matrix or len(matrix) != 16:
            continue
        empty = bpy.data.objects.new(_unique_object_name("{} > {}".format(weapon.name, socket.get("name", "Socket"))),
                                     None)
        empty.empty_display_type = "ARROWS"
        empty.empty_display_size = size
        empty[common.P_ROLE] = "socket"
        empty[common.P_WEAPON] = weapon.uid
        empty["ta_socket"] = socket.get("name", "")
        common.link_only(empty, collection)
        world = _matrix(matrix)
        bone = bone_name(socket.get("bone") or "")
        if root.type == "ARMATURE" and bone and root.data.bones.get(bone) is not None:
            armory.parent_to_bone(empty, root, bone, world)
        else:
            armory.parent_to_object(empty, root, world)


def _required(item, *keys):
    missing = [k for k in keys if not item.get(k)]
    if missing:
        raise ImportError_("the export's manifest.json gives this item no {} (export it again)".format(
            " or ".join(missing)))


def import_weapon(scene, item, export_dir, cache, settings, report):
    st = state.get(scene)
    _required(item, "asset", "mesh_file")
    uid = item["asset"]
    data = ckmesh.read(os.path.join(export_dir, item["mesh_file"]))
    control = armory.ensure_control(scene)
    collection = common.weapons_collection(scene)
    index, weapon = state.find_weapon(st, uid)
    created = weapon is None
    if created:
        weapon = st.weapons.add()
        weapon.name = _weapon_name(st, item)
        weapon.uid = uid
    weapon.asset_name = item.get("asset_name", "")
    weapon.skeletal = bool(data.skinned)

    root = weapon.root if weapon.root is not None and weapon.root.name in bpy.data.objects else None
    mesh_obj = weapon.mesh if weapon.mesh is not None and weapon.mesh.name in bpy.data.objects else None
    for obj in (root, mesh_obj):
        if obj is not None and scene.objects.get(obj.name) is None:
            # Deleted in the 3D View: the armory's pointer kept it alive outside the scene. Exporting it again
            # brings it back.
            common.link_only(obj, collection)
    rebuilt = False
    if root is not None and (root.type == "ARMATURE") != data.skinned:
        # It gained or lost its bones in Unreal: rebuild it (its attachment copies are hung on the new one below).
        for obj in [root] + list(root.children_recursive):
            if obj.get(common.P_ROLE) in ("weapon", "weapon_mesh", "weapon_part", "socket"):
                bpy.data.objects.remove(obj, do_unlink=True)
        root = mesh_obj = None
        rebuilt = True

    unchanged = bool(mesh_obj is not None and item.get("source_id")
                     and mesh_obj.data.get(common.P_SOURCE) == item.get("source_id"))
    if unchanged:
        mesh = mesh_obj.data   # unchanged in Unreal: keep the mesh, its materials and weights as they are here
    else:
        mesh = mesh_obj.data if mesh_obj is not None else bpy.data.meshes.new(weapon.name)
        fill_mesh(mesh, data)
        set_materials(mesh, item.get("materials", []), export_dir, cache)
        mesh[common.P_ASSET] = uid
        mesh[common.P_SOURCE] = item.get("source_id", "")

    if data.skinned:
        if root is None:
            arm = bpy.data.armatures.new(weapon.name + " Skeleton")
            root = bpy.data.objects.new(_unique_object_name(weapon.name), arm)
            root[common.P_ROLE] = "weapon"
            root[common.P_WEAPON] = uid
            common.link_only(root, collection)
            arm.display_type = "STICK"
            root.show_in_front = False
        build_bones(scene, root, data)
        _rehang_bone_children(root)
        if mesh_obj is None:
            mesh_obj = _make_part_object(scene, weapon.name + " Mesh", mesh, root, "weapon_mesh", uid, collection)
        if not unchanged:
            skin(mesh_obj, data)
    else:
        if root is None:
            root = bpy.data.objects.new(_unique_object_name(weapon.name), mesh)
            root[common.P_ROLE] = "weapon"
            root[common.P_WEAPON] = uid
            common.link_only(root, collection)
        mesh_obj = root
    if root.parent != control or root.parent_bone != common.CONTROL_BONE:
        armory.parent_to_bone(root, control, common.CONTROL_BONE)
    weapon.root = root
    weapon.mesh = mesh_obj
    for copy in armory.attachment_copies(scene, weapon_uid=uid):
        if rebuilt or copy.parent is None or copy.parent.name not in bpy.data.objects or \
                (copy.parent != root and copy.parent.parent != root):
            _hang_on_weapon(copy, root, copy.matrix_basis.copy())   # its weapon was rebuilt: hang it on the new one

    # Companion meshes (SK_<gun>_Glass and the like) ride on the weapon.
    for part in item.get("parts", []):
        part_data = ckmesh.read(os.path.join(export_dir, part["mesh_file"]))
        part_obj = next((o for o in root.children if o.get(common.P_ROLE) == "weapon_part"
                         and o.get(common.P_ASSET) == part["asset"]), None)
        if part_obj is not None and scene.objects.get(part_obj.name) is None:
            common.link_only(part_obj, collection)
        part_mesh = part_obj.data if part_obj is not None else bpy.data.meshes.new(
            common.display_name(part.get("asset_name", "Part")))
        fill_mesh(part_mesh, part_data)
        set_materials(part_mesh, part.get("materials", []), export_dir, cache)
        if part_obj is None:
            part_obj = _make_part_object(scene, "{} {}".format(weapon.name, common.display_name(part.get("asset_name", "Part"))),
                                         part_mesh, root if root.type == "ARMATURE" else None, "weapon_part", uid,
                                         collection)
            part_obj[common.P_ASSET] = part["asset"]
            if root.type != "ARMATURE":
                armory.parent_to_object(part_obj, root)
        if root.type == "ARMATURE":
            skin(part_obj, part_data)

    positions = _positions(mesh)
    forward, how = layout.detect_forward(positions, item.get("sockets"), settings.get("weapon_forward", "AUTO"), True)
    weapon.forward = forward
    weapon.up = (0.0, 0.0, 1.0)
    weapon.grip = _grip_point(item.get("sockets"))
    root["ta_forward_from"] = how
    _sockets(scene, weapon, item, root)

    if weapon.action is None or weapon.action.name not in bpy.data.actions:
        weapon.action = armory.make_weapon_action(weapon.name, uid)
    report["weapons_new" if created else "weapons_updated"].append(weapon.name)
    return weapon


# ---------------------------------------------------------------------------------------------------------------------
# Attachments
# ---------------------------------------------------------------------------------------------------------------------
def import_attachment(scene, item, category, export_dir, cache, settings, report):
    st = state.get(scene)
    _required(item, "asset", "mesh_file")
    uid = item["asset"]
    data = ckmesh.read(os.path.join(export_dir, item["mesh_file"]))
    index, attachment = state.find_attachment(st, uid)
    created = attachment is None
    if created:
        attachment = st.attachments.add()
        attachment.uid = uid
        attachment.name = common.attachment_name(item.get("asset_name", "Attachment"))
    attachment.asset_name = item.get("asset_name", "")
    moved_category = attachment.category and attachment.category != category
    attachment.category = category
    mesh = attachment.mesh
    if mesh is None or mesh.name not in bpy.data.meshes:
        mesh = bpy.data.meshes.new(attachment.name)
    unchanged = bool(mesh.get(common.P_SOURCE) == item.get("source_id") and item.get("source_id")
                     and len(mesh.vertices))
    if not unchanged:
        fill_mesh(mesh, data)
        mesh[common.P_ASSET] = uid
        mesh[common.P_SOURCE] = item.get("source_id", "")
        set_materials(mesh, item.get("materials", []), export_dir, cache)
    mesh.use_fake_user = True   # the library keeps it even with no weapon in the file
    attachment.mesh = mesh
    forward, _how = layout.detect_forward(_positions(mesh), item.get("sockets"),
                                          settings.get("attachment_forward", "AUTO"), False)
    attachment.forward = forward
    attachment.up = (0.0, 0.0, 1.0)
    attachment.sockets.clear()
    for socket in item.get("sockets", []):   # its aim points: the game view looks along them
        matrix = socket.get("matrix")
        if matrix and len(matrix) == 16:
            entry = attachment.sockets.add()
            entry.name = socket.get("name", "")
            entry.location = (matrix[3], matrix[7], matrix[11])
    if data.skinned:
        arm = attachment.armature
        if arm is None or arm.name not in bpy.data.armatures:
            arm = bpy.data.armatures.new(attachment.name + " Skeleton")
            arm.use_fake_user = True
        holder = bpy.data.objects.new("TA_tmp_bones", arm)
        scene.collection.objects.link(holder)
        try:
            build_bones(scene, holder, data)
            if not unchanged:
                weights_holder = bpy.data.objects.new("TA_tmp_weights", mesh)
                scene.collection.objects.link(weights_holder)
                skin(weights_holder, data)   # vertex group names and weights live on the mesh
                bpy.data.objects.remove(weights_holder, do_unlink=True)
        finally:
            bpy.data.objects.remove(holder, do_unlink=True)
        attachment.armature = arm
    if moved_category:
        for copy in armory.attachment_copies(scene, attachment_uid=uid):
            copy[common.P_CATEGORY] = category
            copy[common.P_AUTO] = []      # placed again in its new zone
            common.link_only(copy, common.category_collection(scene, category))
    report["attachments_new" if created else "attachments_updated"].append(attachment.name)
    return attachment


def _face_with_kind(st, category, uids):
    """The attachments of this export whose shape does not say which way they point (a short, wide iron sight) face the
    way the rest of their kind does: one kind shares one origin point, and one of them turned sideways fits nowhere."""
    kind = [a for a in st.attachments if a.category == category and a.mesh is not None]
    clear = {a.uid for a in kind if layout.points_clearly(_positions(a.mesh))}
    forward = layout.shared_forward([a.forward for a in kind if a.uid in clear])
    if forward is None:
        return
    for attachment in kind:
        if attachment.uid in uids and attachment.uid not in clear:
            attachment.forward = forward


def _make_copy(scene, attachment, weapon):
    """The attachment's copy on one weapon (sharing the library mesh and skeleton)."""
    name = _unique_object_name(common.short("{} - {}".format(weapon.name, attachment.name), 60))
    collection = common.category_collection(scene, attachment.category)
    if attachment.armature is not None:
        top = bpy.data.objects.new(name, attachment.armature)
        mesh_obj = bpy.data.objects.new(_unique_object_name(name + " Mesh"), attachment.mesh)
        mesh_obj[common.P_ROLE] = "attachment_mesh"
        mesh_obj[common.P_WEAPON] = weapon.uid
        mesh_obj[common.P_ATTACH] = attachment.uid
        common.link_only(mesh_obj, collection)
        armory.parent_to_object(mesh_obj, top)
        modifier = mesh_obj.modifiers.new("Armature", "ARMATURE")
        modifier.object = top
    else:
        top = bpy.data.objects.new(name, attachment.mesh)
    top[common.P_ROLE] = "attachment"
    top[common.P_WEAPON] = weapon.uid
    top[common.P_ATTACH] = attachment.uid
    top[common.P_CATEGORY] = attachment.category
    top[common.P_AUTO] = []
    common.link_only(top, collection)
    _hang_on_weapon(top, weapon.root, Matrix.Identity(4))
    return top


def ensure_copies(scene, weapons=None, attachments=None):
    """Every (weapon, attachment) pair has a copy. Returns how many were made."""
    st = state.get(scene)
    weapons = list(weapons) if weapons is not None else list(st.weapons)
    attachments = list(attachments) if attachments is not None else list(st.attachments)
    existing = {(o.get(common.P_WEAPON), o.get(common.P_ATTACH)) for o in armory.attachment_copies(scene)}
    made = 0
    for weapon in weapons:
        if weapon.root is None:
            continue
        for attachment in attachments:
            if attachment.mesh is None or (weapon.uid, attachment.uid) in existing:
                continue
            _make_copy(scene, attachment, weapon)
            made += 1
    return made


def _at_auto_place(obj):
    auto = list(obj.get(common.P_AUTO, []))
    if len(auto) != 16:
        return True    # never placed (new, or its kind changed)
    current = _flat(obj.matrix_basis)
    return max(abs(a - b) for a, b in zip(current, auto)) <= MATRIX_TOLERANCE


def place_attachments(scene, weapon, reset=False, only_category=None):
    """Places the weapon's attachment copies, each kind with its origins on one point. Copies moved by hand stay where
    they are (unless reset)."""
    st = state.get(scene)
    if weapon.root is None or weapon.mesh is None:
        return 0
    library = {a.uid: a for a in st.attachments}
    copies = armory.attachment_copies(scene, weapon_uid=weapon.uid)
    if not copies:
        return 0
    sockets = []
    for obj in armory.armory_objects(scene):
        if obj.get(common.P_ROLE) == "socket" and obj.get(common.P_WEAPON) == weapon.uid:
            sockets.append({"name": obj.get("ta_socket", ""), "matrix": _flat(obj.matrix_basis)})
    shape = layout.WeaponShape(_positions(weapon.mesh.data), sockets, Vector(weapon.forward), Vector(weapon.up))
    order = {uid: i for i, uid in enumerate(a.uid for a in st.attachments)}
    moved = 0
    occupied = [layout.weapon_box(shape)]   # every kind's stack is placed (in a fixed order) so no two kinds overlap
    for category in common.CATEGORY_IDS:
        mine = sorted((c for c in copies if c.get(common.P_CATEGORY) == category),
                      key=lambda c: order.get(c.get(common.P_ATTACH), 0))
        items = []
        for copy in mine:
            attachment = library.get(copy.get(common.P_ATTACH))
            if attachment is None or attachment.mesh is None:
                continue
            pts = _positions(attachment.mesh)
            if not len(pts):
                continue
            rotation = layout.align_matrix(Vector(attachment.forward), Vector(attachment.up),
                                           Vector(weapon.forward), Vector(weapon.up))
            corners = layout.bbox_corners(pts.min(axis=0), pts.max(axis=0))
            items.append(layout.Item(copy.name, corners, rotation, shape))
        places = layout.place(category, items, shape, occupied)
        if only_category and category != only_category:
            continue
        for copy in mine:
            matrix = places.get(copy.name)
            if matrix is None:
                continue
            if reset or _at_auto_place(copy):
                copy.matrix_basis = matrix
                copy[common.P_AUTO] = _flat(copy.matrix_basis)
                moved += 1
    return moved


# ---------------------------------------------------------------------------------------------------------------------
# A whole request
# ---------------------------------------------------------------------------------------------------------------------
def _window_override():
    window = getattr(bpy.context, "window", None)
    wm = getattr(bpy.context, "window_manager", None)
    if window is None and wm is not None and len(wm.windows):
        window = wm.windows[0]
    return {"window": window} if window is not None else {}


def start_empty_file():
    """A new .blend: Blender's startup file without its objects (the cube, camera and light), add-ons kept."""
    with bpy.context.temp_override(**_window_override()):
        bpy.ops.wm.read_homefile(use_empty=True)


def show_action_editor():
    """A file TriaxisArmory makes opens with the Action Editor where the start-up layout has its Timeline: its action
    list is where weapons are switched. Switched as the editor's own menu does it (the channel list shows); its size,
    and every other editor and workspace, stay. Returns how many Timelines became Action Editors."""
    wm = getattr(bpy.context, "window_manager", None)
    changed = 0
    for window in (wm.windows if wm is not None else []):
        screen = window.screen
        if screen is None:
            continue
        for area in screen.areas:
            if area.type != "DOPESHEET_EDITOR" or area.ui_type != "TIMELINE":
                continue
            override = {"window": window, "screen": screen, "area": area}
            region = next((r for r in area.regions if r.type == "WINDOW"), None)
            if region is not None:
                override["region"] = region
            try:
                with bpy.context.temp_override(**override):
                    area.ui_type = "DOPESHEET"
                    area.spaces.active.ui_mode = "ACTION"
                space = area.spaces.active
                if not space.show_region_channels:
                    space.show_region_channels = True
            except (TypeError, RuntimeError, AttributeError) as error:
                common.log("could not open the Action Editor: {}".format(error))
                continue
            changed += 1
    return changed


def _made_by_armory(scene, st):
    """A file holding only TriaxisArmory's objects (weapons, attachments, sockets, the control): one it made."""
    objs = list(scene.objects)
    return bool(objs) and (len(st.weapons) or len(st.attachments)) and \
        all(o.get(common.P_ROLE) is not None for o in objs)


def _layout_once(scene, st, created):
    """The Action Editor for a file this import made, and once for one an older TriaxisArmory (1.1.1 or before) made.
    Every import marks the scene, so a file of the user's, or a Timeline the user put back, is never changed again."""
    if scene.get(common.P_LAYOUT) is not None and not created:
        return
    switch = created or _made_by_armory(scene, st)
    if switch:
        show_action_editor()
    scene[common.P_LAYOUT] = 1 if switch else 0


def native_path(path):
    """A path from Unreal as Windows writes it: Unreal normalizes a network path to "//server/share/...", which
    Blender would read as "relative to the open .blend" (it neither opens nor saves it)."""
    if path and os.name == "nt" and path.startswith("//") and not path.startswith("///"):
        return path.replace("/", "\\")
    return path


def open_file(path):
    """Opens an existing .blend in this (windowless) Blender before importing into it."""
    with bpy.context.temp_override(**_window_override()):
        bpy.ops.wm.open_mainfile(filepath=path, load_ui=False)


def _save(path):
    with bpy.context.temp_override(**_window_override()):
        bpy.ops.wm.save_as_mainfile(filepath=path)


MIN_BLENDER = (4, 4)   # action slots: the rig, the weapon control and the shown weapon share one action


def run(request):
    """Imports one request. Returns the result dict written back to the engine (Unreal or Unity)."""
    started = time.time()
    if tuple(bpy.app.version[:2]) < MIN_BLENDER:
        raise ImportError_("This is Blender {}; TriaxisArmory needs Blender {}.{} or newer (its weapons share one action "
                           "with your rig through action slots). Install it and pick it in the engine's TriaxisArmory "
                           "settings (Blender Executable / Blender Program).".format(
                               bpy.app.version_string, MIN_BLENDER[0], MIN_BLENDER[1]))
    export_dir = request.get("export_dir") or ""
    manifest_path = os.path.join(export_dir, "manifest.json")
    if not export_dir or not os.path.isfile(manifest_path):
        raise ImportError_("The export {} is gone (old exports are cleaned up): export again.".format(
            manifest_path if export_dir else "(the request names none)"))
    try:
        with open(manifest_path, encoding="utf-8") as handle:
            manifest = json.load(handle)
    except (OSError, ValueError) as error:
        raise ImportError_("The export's manifest.json is unreadable ({}): export again.".format(error))
    if not isinstance(manifest, dict) or manifest.get("format", "triaxis_armory_export") != "triaxis_armory_export" \
            or int(manifest.get("version", 1)) > 1:
        raise ImportError_("{} is not a TriaxisArmory export this add-on reads (format {}, version {}): update the "
                           "Blender add-on.".format(manifest_path, manifest.get("format"), manifest.get("version")))
    category = manifest.get("category", request.get("category", "weapons"))
    if category != "weapons" and category not in common.CATEGORY_IDS:
        raise ImportError_("Unknown kind '{}' in the export: update the Blender add-on.".format(category))
    if bpy.data.filepath and tuple(bpy.data.version[:2]) > tuple(bpy.app.version[:2]):
        raise ImportError_("{} was saved by Blender {}.{}, newer than this Blender {}: importing and saving here would "
                           "lose data. Open it in Blender {}.{}, or pick that Blender in the engine's TriaxisArmory "
                           "settings (Unreal: Blender Executable; Unity: Blender Program).".format(
                               os.path.basename(bpy.data.filepath), bpy.data.version[0], bpy.data.version[1],
                               bpy.app.version_string, bpy.data.version[0], bpy.data.version[1]))
    settings = manifest.get("settings", {})
    created = False
    blend_file = request.get("blend_file") or ""
    report = {"weapons_new": [], "weapons_updated": [], "attachments_new": [], "attachments_updated": []}
    messages = []
    saved = False

    items = manifest.get("items", [])
    if not items:
        raise ImportError_("The export has nothing in it.")
    if blend_file and not bpy.data.filepath and request.get("save_after", True):
        first_error = None
        for entry in items:   # nothing readable: no new, empty .blend
            try:
                ckmesh.read(os.path.join(export_dir, entry.get("mesh_file") or ""))
                first_error = None
                break
            except Exception as error:  # noqa: BLE001
                first_error = first_error or "{}: {}".format(entry.get("asset_name", "?"), error)
        if first_error:
            raise ImportError_("Nothing imported: " + first_error)
        os.makedirs(os.path.dirname(blend_file), exist_ok=True)
        created = True
        _save(blend_file)   # a new file is saved first, so textures can sit next to it with relative paths
    elif blend_file and bpy.data.filepath and common.norm_path(bpy.data.filepath) != common.norm_path(blend_file):
        raise ImportError_("This Blender has {} open, not {}.".format(bpy.data.filepath, blend_file))

    scene = bpy.context.scene
    st = state.get(scene)
    _layout_once(scene, st, created)
    cache = {}
    active = common.view_layer_of(scene).objects.active
    if active is not None and active.mode != "OBJECT":
        # Meshes and bones are rebuilt: Edit Mode refuses that ("Cannot add vertices in edit mode"). The user's edits
        # are kept (leaving Edit Mode writes them to the mesh first).
        armory._mode_set(scene, active, "OBJECT")
    armory.ensure_control(scene)
    wm = getattr(bpy.context, "window_manager", None)
    common.link_collections(scene)   # TriaxisArmory's collections in the scene again (renamed or unlinked ones too)
    if wm is not None and not bpy.app.background:
        wm.progress_begin(0, max(1, len(items)))
    # uids, not the items: a reference to a CollectionProperty item dangles once the collection grows (the next
    # st.weapons.add() moves the array), and reading it then gives garbage or crashes Blender.
    new_weapons, new_attachments = [], []
    try:
        for step, item in enumerate(items):
            try:
                if category == "weapons":
                    new_weapons.append(import_weapon(scene, item, export_dir, cache, settings, report).uid)
                else:
                    new_attachments.append(import_attachment(scene, item, category, export_dir, cache, settings,
                                                             report).uid)
            except Exception as error:  # noqa: BLE001  (one bad asset must not stop the others)
                messages.append("{}: {}".format(item.get("asset_name", "?"), error))
                common.log("import of {} failed: {}".format(item.get("asset_name"), error))
            if wm is not None and not bpy.app.background:
                wm.progress_update(step + 1)
    finally:
        if wm is not None and not bpy.app.background:
            wm.progress_end()

    uids_weapons = set(new_weapons)
    uids_attachments = set(new_attachments)
    if category == "weapons":
        ensure_copies(scene, weapons=[w for w in st.weapons if w.uid in uids_weapons])
        for weapon in st.weapons:
            if weapon.uid in uids_weapons:
                place_attachments(scene, weapon)
    else:
        if settings.get("attachment_forward", "AUTO") not in layout.UNREAL_TO_BLENDER_AXIS:   # not told by the user
            _face_with_kind(st, category, uids_attachments)
        ensure_copies(scene, attachments=[a for a in st.attachments if a.uid in uids_attachments])
        for weapon in st.weapons:
            place_attachments(scene, weapon)
        if not len(st.weapons):
            messages.append("No weapons in this file yet: the attachments are kept and go onto every weapon you "
                            "export next.")

    if not st.active_uid or state.find_weapon(st, st.active_uid)[1] is None:
        first = new_weapons[0] if new_weapons else (st.weapons[0].uid if len(st.weapons) else None)
        if first is not None:
            armory.activate_weapon(scene, first)
    else:
        armory.activate_weapon(scene, st.active_uid)
    armory.refresh_visibility(scene)
    state.bump(st)

    if category == "weapons":
        what = "{} weapon(s)".format(len(report["weapons_new"]) + len(report["weapons_updated"]))
    else:
        what = "{} {}".format(len(report["attachments_new"]) + len(report["attachments_updated"]),
                              common.CATEGORY_LABEL.get(category, category).lower())
    updated = len(report["weapons_updated"]) + len(report["attachments_updated"])
    failed = len(items) - len(new_weapons) - len(new_attachments)
    for missing in cache.get(materials.MISSING_KEY, []):
        messages.append(missing)
    summary = "Imported {}{} at {}".format(what, " ({} updated)".format(updated) if updated else "", common.now_text())
    if failed:
        summary = "{} of {} failed ({}); {}".format(failed, len(items), messages[0] if messages else "?",
                                                    summary[0].lower() + summary[1:])
    st.last_import = summary
    if request.get("save_after", True) and (blend_file or bpy.data.filepath):
        try:
            _save(blend_file or bpy.data.filepath)
            saved = True
        except RuntimeError as error:   # read-only file or folder: the import is in this Blender, unsaved
            messages.append("Could not save {}: {}".format(blend_file or bpy.data.filepath, str(error).strip()))
            summary += " but NOT saved ({})".format(str(error).strip())
    return {
        "format": "triaxis_armory_result",
        "version": 1,
        "id": request.get("id"),
        "ok": bool(new_weapons or new_attachments) or not failed,
        "summary": summary + (" and saved" if saved else ""),
        "messages": messages,
        "category": category,
        "report": report,
        "blend_file": bpy.data.filepath,
        "saved": saved,
        "seconds": round(time.time() - started, 2),
        "blender": bpy.app.version_string,
    }
