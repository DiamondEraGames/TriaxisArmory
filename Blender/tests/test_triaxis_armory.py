# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Headless test of the TriaxisArmory Blender add-on (no Unreal needed: the exports are made here in Unreal's format).

    blender -b --factory-startup --python test_triaxis_armory.py -- --addon <Resources/Blender> --out <folder>
        [--arp <a .blend with an Auto-Rig Pro armature>] [--arp-object Rig_FP] [--renders]

Prints "TRIAXIS TEST PASSED n/n" or "TRIAXIS TEST FAILED k/n" and writes <out>/report.json.
"""

import json
import math
import os
import re
import shutil
import sys
import tempfile
import time
import traceback

import bpy  # type: ignore
import numpy as np
from mathutils import Matrix, Vector  # type: ignore

ARGS = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []


_FINGER_RE = re.compile(r"(index|middle|ring|pinky)[^a-z0-9]*0?1(?![0-9])")


def palm_of(rig_obj, hand):
    """The palm centre, world space: halfway from the wrist (the hand bone's head) to the knuckles (the first joints of
    index, middle, ring, pinky) when the hand has finger bones, else the hand bone's middle."""
    pb = rig_obj.pose.bones[hand]
    pts = []
    for b in rig_obj.data.bones[hand].children_recursive:
        low = b.name.lower()
        if not b.use_deform or any(k in low for k in ("base", "meta", "palm", "carpal", "offset")):
            continue
        if _FINGER_RE.search(low.split(":")[-1].replace("righthand", "").replace("lefthand", "")):
            pts.append(rig_obj.matrix_world @ rig_obj.pose.bones[b.name].head)
    if not pts:
        return rig_obj.matrix_world @ ((pb.head + pb.tail) * 0.5)
    wrist = rig_obj.matrix_world @ pb.head
    return wrist + (sum(pts, Vector()) / len(pts) - wrist) * 0.5


def arg(name, default=None):
    return ARGS[ARGS.index(name) + 1] if name in ARGS and ARGS.index(name) + 1 < len(ARGS) else default


ADDON_DIR = os.path.abspath(arg("--addon"))
OUT = os.path.abspath(arg("--out", os.path.join(tempfile.gettempdir(), "triaxis_test")))
ARP_FILE = arg("--arp")
ARP_OBJECT = arg("--arp-object", "Rig_FP")
RENDERS = "--renders" in ARGS
if os.path.isdir(OUT):
    shutil.rmtree(OUT, ignore_errors=True)
os.makedirs(OUT, exist_ok=True)
BRIDGE = os.path.join(OUT, "Bridge")
os.environ["TRIAXIS_ARMORY_BRIDGE"] = BRIDGE
sys.path.insert(0, ADDON_DIR)

import triaxis_armory as ta  # noqa: E402
from triaxis_armory import armory, ckmesh, common, importer, rig, state  # noqa: E402

RESULTS = []


def check(name, ok, detail=""):
    RESULTS.append({"name": name, "ok": bool(ok), "detail": str(detail)})
    text = "" if detail is None or (isinstance(detail, str) and not detail) else str(detail)
    print("{} {}{}".format("  ok  " if ok else "  FAIL", name, " :: " + text if text else ""))
    return ok


# ---------------------------------------------------------------------------------------------------------------------
# Synthetic exports in Unreal's format
# ---------------------------------------------------------------------------------------------------------------------
FACES = ((0, 1, 3, 2), (4, 6, 7, 5), (0, 4, 5, 1), (2, 3, 7, 6), (0, 2, 6, 4), (1, 5, 7, 3))
NORMALS = ((-1, 0, 0), (1, 0, 0), (0, -1, 0), (0, 1, 0), (0, 0, -1), (0, 0, 1))


def boxes(parts):
    """parts: [(lo, hi, bone[, material group])] -> MeshData (quads, flat normals, one UV channel), per-vertex bone."""
    positions, sizes, corners, normals, vbones, fgroups = [], [], [], [], [], []
    for part in parts:
        lo, hi, bone = part[:3]
        group = part[3] if len(part) > 3 else 0
        base = len(positions)
        for x in (lo[0], hi[0]):
            for y in (lo[1], hi[1]):
                for z in (lo[2], hi[2]):
                    positions.append((x, y, z))
                    vbones.append(bone)
        # FACES are written for corners indexed x*4 + y*2 + z
        for face, normal in zip(FACES, NORMALS):
            sizes.append(4)
            fgroups.append(group)
            for c in face:
                corners.append(base + c)
                normals.append(normal)
    data = ckmesh.MeshData()
    data.positions = np.array(positions, np.float32)
    data.face_sizes = np.array(sizes, np.int32)
    data.corner_verts = np.array(corners, np.int32)
    data.face_groups = np.array(fgroups, np.int32)
    # winding check is not this test's job; normals carry the shading
    data.normals = np.array(normals, np.float32)
    data.uvs = [np.zeros((len(corners), 2), np.float32)]
    data.groups = [{"slot": "Slot{}".format(g), "material": "", "source": g} for g in range(max(fgroups) + 1)]
    return data, vbones


def write_item(folder, index, name, asset, parts, bones=None, sockets=None, material_color=(0.3, 0.3, 0.3)):
    data, vbones = boxes(parts)
    if bones:
        data.bones = bones
        data.skin_counts = np.ones(len(data.positions), np.int32)
        data.skin_bones = np.array(vbones, np.int32)
        data.skin_weights = np.ones(len(data.positions), np.float32)
    file = "item_{}.ckmesh".format(index)
    ckmesh.write(os.path.join(folder, file), data)
    return {
        "id": index, "name": name, "asset": asset, "asset_name": name, "type": "skeletal" if bones else "static",
        "mesh_file": file, "source_id": "src-{}-{:.6f}".format(name, float(np.abs(data.positions).sum())),
        "materials": [{"slot": "Slot{}".format(g), "material": "/Game/Test/M_{}_{}".format(name, g),
                       "material_name": "M_{}_{}".format(name, g), "textures": {},
                       "base_color_value": [min(1.0, c + 0.25 * g) for c in material_color] + [1.0],
                       "blend_mode": "opaque"} for g in range(len(data.groups))],
        "sockets": sockets or [],
    }


def ident_matrix(t=(0.0, 0.0, 0.0)):
    m = Matrix.Translation(Vector(t))
    return [m[r][c] for r in range(4) for c in range(4)]


def rifle_parts(length_scale=1.0):
    s = length_scale
    return [
        ((-0.02, -0.15, 0.0), (0.02, 0.20, 0.06), 0),       # receiver
        ((-0.008, -0.45 * s, 0.035), (0.008, -0.15, 0.05), 0),  # barrel (front = -Y)
        ((-0.02, 0.20, -0.02), (0.02, 0.45, 0.07), 0, 1),    # stock (second material: the furniture)
        ((-0.015, 0.08, -0.10), (0.015, 0.13, 0.0), 0),      # pistol grip
        ((-0.012, -0.08, -0.12), (0.012, 0.0, 0.0), 1),      # magazine (bone 1)
    ]


RIFLE_BONES = [
    {"name": "weapon_root", "parent": -1, "matrix": ident_matrix()},
    {"name": "mag", "parent": 0, "matrix": ident_matrix((0.0, -0.04, 0.0))},
]
RIFLE_SOCKETS = [
    {"name": "Muzzle", "bone": "weapon_root", "matrix": ident_matrix((0.0, -0.45, 0.0425))},
    {"name": "sight_rear", "bone": "weapon_root", "matrix": ident_matrix((0.0, 0.12, 0.07))},
    {"name": "sight_front", "bone": "weapon_root", "matrix": ident_matrix((0.0, -0.10, 0.07))},
]
PISTOL_PARTS = [
    ((-0.02, -0.012, 0.0), (0.17, 0.012, 0.035), 0),     # slide, front = +X
    ((-0.02, -0.014, -0.11), (0.03, 0.014, 0.0), 0),     # grip at the back
]
ATTACHMENTS = {   # +X forward, as Unreal attachment meshes usually are
    "scopes": ("SM_Attach_Scope", [((-0.08, -0.02, 0.0), (0.08, 0.02, 0.04), 0)]),
    "lasers_lights": ("SM_Attach_Laser", [((0.0, -0.015, 0.0), (0.06, 0.015, 0.03), 0)]),
    "underbarrels": ("SM_Attach_Foregrip", [((-0.015, -0.015, -0.09), (0.015, 0.015, 0.0), 0)]),
    "stocks": ("SM_Attach_Stock", [((-0.25, -0.02, -0.05), (0.0, 0.02, 0.04), 0)]),
    "grips": ("SM_Attach_Grip", [((-0.02, -0.015, -0.10), (0.02, 0.015, 0.0), 0)]),
    "muzzles": ("SM_Attach_Suppressor", [((0.0, -0.018, -0.018), (0.18, 0.018, 0.018), 0)]),
    "other": ("SM_Attach_Drum", [((-0.06, -0.04, -0.12), (0.06, 0.04, 0.0), 0)]),
}


def make_export(request_id, category, items_spec, settings=None):
    folder = os.path.join(BRIDGE, "Exports", request_id)
    os.makedirs(folder, exist_ok=True)
    items = []
    for index, spec in enumerate(items_spec):
        spec = dict(spec)
        spec.pop("index", None)
        items.append(write_item(folder, index, **spec))
    manifest = {"format": "triaxis_armory_export", "version": 1, "category": category, "items": items,
                "settings": settings or {"weapon_forward": "AUTO", "attachment_forward": "AUTO"}}
    with open(os.path.join(folder, "manifest.json"), "w", encoding="utf-8") as handle:
        json.dump(manifest, handle, indent=1)
    return folder


BLEND = os.path.join(OUT, "Armory_Test.blend")


def run_request(request_id, category, items_spec, create=False):
    folder = make_export(request_id, category, items_spec)
    request = {"format": "triaxis_armory_request", "version": 1, "id": request_id, "category": category,
               "export_dir": folder, "blend_file": BLEND, "create": create, "save_after": True, "target_pid": 0}
    path = os.path.join(BRIDGE, "Requests", request_id + ".json")
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "w", encoding="utf-8") as handle:
        json.dump(request, handle)
    claimed = ta.bridge.claim(path)
    result = ta.bridge.process(claimed)
    with open(os.path.join(BRIDGE, "Results", request_id + ".json"), encoding="utf-8") as handle:
        written = json.load(handle)
    return result, written


def world_box(objs):
    depsgraph = bpy.context.evaluated_depsgraph_get()
    pts = []
    for obj in objs:
        ev = obj.evaluated_get(depsgraph)
        if ev.type != "MESH":
            continue
        mesh = ev.to_mesh()
        mw = ev.matrix_world
        pts.extend([mw @ v.co for v in mesh.vertices])
        ev.to_mesh_clear()
    arr = np.array([tuple(p) for p in pts])
    return arr.min(axis=0), arr.max(axis=0)


def visible(obj):
    return not obj.hide_get(view_layer=bpy.context.view_layer) and not obj.hide_render


def flush_timers():
    """Runs the deferred action check the depsgraph handler queues (timers do not tick in a script)."""
    for scene in bpy.data.scenes:
        if scene.name in armory._PENDING:
            armory._PENDING.discard(scene.name)
            armory.check_actions(scene)


def has_keys(action):
    if action is None:
        return False
    if hasattr(action, "layers"):
        for layer in action.layers:
            for strip in layer.strips:
                for bag in getattr(strip, "channelbags", []):
                    if len(bag.fcurves):
                        return True
    try:
        return len(action.fcurves) > 0
    except AttributeError:
        return False


def render(path, camera_location, target, lens=50, ortho=None):
    scene = bpy.context.scene
    scene.render.engine = "BLENDER_WORKBENCH"
    shading = scene.display.shading
    shading.light = "STUDIO"
    shading.color_type = "MATERIAL"
    shading.show_cavity = True
    shading.show_object_outline = True
    scene.render.resolution_x = 1600
    scene.render.resolution_y = 1000
    scene.render.film_transparent = False
    cam_data = bpy.data.cameras.new("TA_TestCam")
    if ortho:
        cam_data.type = "ORTHO"
        cam_data.ortho_scale = ortho
    cam_data.lens = lens
    cam = bpy.data.objects.new("TA_TestCam", cam_data)
    scene.collection.objects.link(cam)
    cam.location = camera_location
    direction = Vector(target) - Vector(camera_location)
    cam.rotation_euler = direction.to_track_quat("-Z", "Y").to_euler()
    scene.camera = cam
    scene.render.filepath = path
    bpy.ops.render.render(write_still=True)
    bpy.data.objects.remove(cam, do_unlink=True)
    bpy.data.cameras.remove(cam_data)


# ---------------------------------------------------------------------------------------------------------------------
RIGIFY_FILE = os.path.join(OUT, "rigify_rig.blend")


def make_rigify_file():
    """A generated Rigify rig (and its metarig), made now while the startup file's context is whole."""
    import addon_utils
    addon_utils.enable("rigify", default_set=True)
    bpy.ops.object.armature_human_metarig_add()
    meta = bpy.context.active_object
    meta.location = (1.5, 0.0, 0.0)
    bpy.ops.pose.rigify_generate()
    objs = {o for o in bpy.data.objects if o.type == "ARMATURE"}
    bpy.data.libraries.write(RIGIFY_FILE, objs, fake_user=False)
    for obj in list(bpy.data.objects):
        bpy.data.objects.remove(obj, do_unlink=True)


def check_extension_manifest():
    """blender_manifest.toml must pass Blender's own validator (1.0.0's tagline and permission text were over
    64 characters, so Blender refused to install the add-on as an extension)."""
    import subprocess
    if bpy.app.version < (4, 2, 0):
        return
    folder = os.path.join(ADDON_DIR, "triaxis_armory")
    run = subprocess.run([bpy.app.binary_path, "--factory-startup", "--command", "extension", "validate", folder],
                         capture_output=True, text=True, timeout=120, creationflags=getattr(subprocess, "CREATE_NO_WINDOW", 0))
    check("extension manifest passes Blender's validator", run.returncode == 0,
          (run.stdout + run.stderr).strip().splitlines()[-2:] if run.returncode else "")


def main():
    make_rigify_file()
    check_extension_manifest()
    ta.register()
    check("add-on registered", ta.is_registered())

    # 1. Weapons into a new file
    result, written = run_request("r1", "weapons", [
        {"index": 0, "name": "SK_TestRifle", "asset": "/Game/Test/SK_TestRifle.SK_TestRifle",
         "parts": rifle_parts(), "bones": RIFLE_BONES, "sockets": RIFLE_SOCKETS, "material_color": (0.25, 0.3, 0.35)},
        {"index": 1, "name": "SM_TestPistol", "asset": "/Game/Test/SM_TestPistol.SM_TestPistol",
         "parts": PISTOL_PARTS, "material_color": (0.35, 0.3, 0.25)},
    ], create=True)
    scene = bpy.context.scene
    st = state.get(scene)
    check("weapons: result ok and saved", written.get("ok") and written.get("saved") and os.path.isfile(BLEND),
          written.get("summary"))
    check("weapons: two in the list", len(st.weapons) == 2, [w.name for w in st.weapons])
    rifle = st.weapons[0]
    pistol = st.weapons[1]
    check("weapon names without type prefix", (rifle.name, pistol.name) == ("TestRifle", "TestPistol"))
    control = st.control
    check("weapon control exists (armature + bone)", control is not None and control.data.bones.get(common.CONTROL_BONE))
    for w in (rifle, pistol):
        check("{}: parented to the control bone".format(w.name),
              w.root.parent == control and w.root.parent_bone == common.CONTROL_BONE)
        check("{}: at the origin".format(w.name),
              all(abs(w.root.matrix_world[r][c] - (1.0 if r == c else 0.0)) < 1e-6 for r in range(4) for c in range(4)),
              w.root.matrix_world.translation)
        check("{}: own action, tagged, no keys, fake user".format(w.name),
              w.action is not None and w.action.get(common.P_WEAPON) == w.uid and not has_keys(w.action)
              and w.action.use_fake_user)
    slots = np.empty(len(rifle.mesh.data.polygons), np.int32)
    rifle.mesh.data.polygons.foreach_get("material_index", slots)
    check("rifle: two material slots, the stock's 6 faces on the second",
          len(rifle.mesh.data.materials) == 2 and int((slots == 1).sum()) == 6 and
          rifle.mesh.data.materials[1].name.startswith("M_SK_TestRifle_1"), (len(rifle.mesh.data.materials), np.bincount(slots)))
    check("rifle: armature with its two bones", rifle.root.type == "ARMATURE" and
          set(b.name for b in rifle.root.data.bones) == {"weapon_root", "mag"})
    check("rifle: mesh skinned (vertex groups + armature modifier)",
          rifle.mesh.vertex_groups.get("mag") is not None and
          any(m.type == "ARMATURE" and m.object == rifle.root for m in rifle.mesh.modifiers))
    check("rifle: forward -Y from the Muzzle socket", (Vector(rifle.forward) - Vector((0, -1, 0))).length < 1e-6
          and rifle.root.get("ta_forward_from") == "muzzle socket", (tuple(rifle.forward), rifle.root.get("ta_forward_from")))
    check("pistol: forward +X from its thin front", (Vector(pistol.forward) - Vector((1, 0, 0))).length < 1e-6,
          (tuple(pistol.forward), pistol.root.get("ta_forward_from")))
    sockets = [o for o in armory.armory_objects(scene) if o.get(common.P_ROLE) == "socket"]
    check("rifle: 3 socket arrows, hidden by default", len(sockets) == 3 and not any(visible(o) for o in sockets))
    check("first weapon shown, the other hidden", visible(rifle.root) and visible(rifle.mesh) and not visible(pistol.root))
    check("control holds the rifle's action", armory.current_action(control) == rifle.action)
    check("rifle armature plays the same action", armory.current_action(rifle.root) == rifle.action)

    # 2. Switching weapons through the Action Editor (the holder's action) and the handler
    armory.assign_action(control, pistol.action)
    armory.on_depsgraph_update(scene)
    flush_timers()
    check("action switch shows the pistol", visible(pistol.root) and not visible(rifle.root) and not visible(rifle.mesh))
    check("hidden rifle's armature rests (no action)", armory.current_action(rifle.root) is None)
    dup = rifle.action.copy()
    dup.name = "TestRifle_Reload"
    armory.assign_action(control, dup)
    armory.on_depsgraph_update(scene)
    flush_timers()
    check("a copy of the rifle's action shows the rifle", visible(rifle.root) and not visible(pistol.root)
          and st.active_uid == rifle.uid)
    st.active_index = 1
    check("clicking the pistol in the list puts its action on", armory.current_action(control) == pistol.action
          and visible(pistol.root))
    st.active_index = 0
    check("clicking the rifle keeps a rifle action already on", armory.current_action(control) == rifle.action)

    # 3. Attachments, one export per kind
    for index, category in enumerate(common.CATEGORY_IDS):
        name, parts = ATTACHMENTS[category]
        result, written = run_request("a{}".format(index), category, [
            {"index": 0, "name": name, "asset": "/Game/Test/{}.{}".format(name, name), "parts": parts,
             "material_color": (0.6, 0.45, 0.2)}])
        check("{}: imported".format(category), written.get("ok"), written.get("summary"))
    check("library has 7 attachments", len(st.attachments) == 7)
    copies = armory.attachment_copies(scene)
    check("every weapon has a copy of each (14)", len(copies) == 14, len(copies))
    check("copies share the library mesh", all(c.data == state.find_attachment(st, c.get(common.P_ATTACH))[1].mesh
                                               for c in copies))
    armory.activate_weapon(scene, rifle.uid)
    rifle_lo, rifle_hi = world_box([rifle.mesh])
    rmid = (rifle_lo + rifle_hi) * 0.5
    zones = {}
    for c in armory.attachment_copies(scene, weapon_uid=rifle.uid):
        zones[c.get(common.P_CATEGORY)] = world_box([c])
    tol = 1e-4
    lo, hi = zones["scopes"]
    check("scope above the rifle", lo[2] > rifle_hi[2] + tol, (lo, rifle_hi))
    lo, hi = zones["muzzles"]
    check("suppressor in front of the muzzle (-Y)", hi[1] < rifle_lo[1] - tol, (hi, rifle_lo))
    check("suppressor turned along the barrel", (hi[1] - lo[1]) > 0.15 and (hi[0] - lo[0]) < 0.05, (lo, hi))
    check("suppressor on the bore line", abs((lo[2] + hi[2]) * 0.5 - 0.0425) < 0.002, (lo[2] + hi[2]) * 0.5)
    lo, hi = zones["underbarrels"]
    check("foregrip under the front half", hi[2] < rifle_lo[2] - tol and (lo[1] + hi[1]) * 0.5 < rmid[1], (lo, hi))
    lo, hi = zones["grips"]
    check("grip under the back half", hi[2] < rifle_lo[2] - tol and (lo[1] + hi[1]) * 0.5 > rmid[1], (lo, hi))
    lo, hi = zones["stocks"]
    check("stock behind (+Y)", lo[1] > rifle_hi[1] + tol, (lo, rifle_hi))
    lo, hi = zones["lasers_lights"]
    check("laser to the right (-X for a -Y gun)", hi[0] < rifle_lo[0] - tol, (hi, rifle_lo))
    lo, hi = zones["other"]
    check("other to the left (+X)", lo[0] > rifle_hi[0] + tol, (lo, rifle_hi))
    check("rifle's attachments shown, pistol's hidden",
          all(visible(c) for c in armory.attachment_copies(scene, rifle.uid)) and
          not any(visible(c) for c in armory.attachment_copies(scene, pistol.uid)))
    armory.activate_weapon(scene, pistol.uid)
    pistol_lo, pistol_hi = world_box([pistol.root])
    lo, hi = world_box([c for c in armory.attachment_copies(scene, pistol.uid) if c.get(common.P_CATEGORY) == "muzzles"])
    check("pistol suppressor in front (+X) and along X", lo[0] > pistol_hi[0] + 1e-4 and (hi[0] - lo[0]) > 0.15, (lo, hi))
    armory.activate_weapon(scene, rifle.uid)

    if RENDERS:
        st.show_sockets = True
        render(os.path.join(OUT, "01_rifle_attachments_side.png"), (1.6, 0.0, 0.15), (0.0, 0.0, 0.0), ortho=1.6)
        render(os.path.join(OUT, "02_rifle_attachments_3q.png"), (1.1, -1.3, 0.8), (0.0, 0.0, 0.0), lens=45)
        st.show_sockets = False

    # 4. Toggles, Unhide All, moves kept
    one = armory.attachment_copies(scene, rifle.uid)[0]
    one.ta_enabled = False
    check("eye toggle hides one attachment", not visible(one))
    one.ta_enabled = True
    armory.set_show_all(scene, True)
    every = [o for o in armory.armory_objects(scene) if o.get(common.P_ROLE) in
             ("weapon", "weapon_mesh", "attachment")]
    check("Unhide All shows every weapon and attachment", all(visible(o) for o in every))
    if RENDERS:
        render(os.path.join(OUT, "03_unhide_all.png"), (1.1, -1.3, 0.8), (0.0, 0.0, 0.0), lens=40)
    armory.set_show_all(scene, False)
    check("Show Active Weapon Only hides the pistol again", not visible(pistol.root))
    scope = next(c for c in armory.attachment_copies(scene, rifle.uid) if c.get(common.P_CATEGORY) == "scopes")
    scope.location.z -= 0.05
    moved = scope.matrix_basis.copy()
    run_request("a_again", "scopes", [{"index": 0, "name": "SM_Attach_Scope", "asset": "/Game/Test/SM_Attach_Scope.SM_Attach_Scope",
                                      "parts": ATTACHMENTS["scopes"][1]}])
    check("re-export keeps a hand-moved attachment", (scope.matrix_basis.translation - moved.translation).length < 1e-6)
    check("re-export made no second copy", len(armory.attachment_copies(scene)) == 14)
    importer.place_attachments(scene, rifle, reset=True)
    check("Reset Attachment Places puts it back", (scope.matrix_basis.translation - moved.translation).length > 0.04)

    # 5. Weapon re-export with a longer barrel: same objects, mesh updated, action kept
    old_root, old_action = rifle.root, rifle.action
    run_request("r2", "weapons", [
        {"index": 0, "name": "SK_TestRifle", "asset": "/Game/Test/SK_TestRifle.SK_TestRifle",
         "parts": rifle_parts(1.3), "bones": RIFLE_BONES,
         "sockets": [dict(RIFLE_SOCKETS[0], matrix=ident_matrix((0.0, -0.585, 0.0425)))] + RIFLE_SOCKETS[1:]}])
    rifle = state.find_weapon(st, "/Game/Test/SK_TestRifle.SK_TestRifle")[1]
    check("re-export updates in place", rifle.root == old_root and rifle.action == old_action and len(st.weapons) == 2)
    lo, hi = world_box([rifle.mesh])
    check("re-export: longer barrel arrived", lo[1] < -0.58, lo)
    slots = np.empty(len(rifle.mesh.data.polygons), np.int32)
    rifle.mesh.data.polygons.foreach_get("material_index", slots)
    check("re-export: the stock keeps its own material", int((slots == 1).sum()) == 6, np.bincount(slots))
    supp = next(c for c in armory.attachment_copies(scene, rifle.uid) if c.get(common.P_CATEGORY) == "muzzles")
    slo, shi = world_box([supp])
    check("re-export: suppressor re-placed in front of the new muzzle", shi[1] < lo[1], (shi, lo))

    # 6. Rigify rig
    with bpy.data.libraries.load(RIGIFY_FILE, link=False) as (src, dst):
        dst.objects = list(src.objects)
    for obj in dst.objects:
        if obj is not None:
            scene.collection.objects.link(obj)
    meta = next(o for o in dst.objects if o is not None and o.name.startswith("metarig"))
    rigify = next(o for o in dst.objects if o is not None and o.type == "ARMATURE" and o.data.get("rig_id")
                  and not o.name.startswith("metarig"))
    bpy.context.view_layer.update()
    kind, right, left, root = rig.detect(rigify)
    check("Rigify detected", kind == "RIGIFY" and right == "DEF-hand.R" and left == "DEF-hand.L" and root == "root",
          (kind, right, left, root))
    check("metarig detected as a metarig", rig.detect(meta)[0] == "RIGIFY_METARIG", rig.detect(meta))
    meta.hide_set(True)
    ok, message = rig.assign(scene, rigify)
    check("Assign Rig (Rigify)", ok and st.rig == rigify, message)
    bpy.context.view_layer.update()
    hand = rigify.matrix_world @ rigify.pose.bones["DEF-hand.R"].matrix
    palm = palm_of(rigify, "DEF-hand.R")
    grip_world = rifle.root.matrix_world.translation
    check("weapon grip in the right palm", (grip_world - palm).length < 1e-4, (grip_world, palm))
    fwd = (rifle.root.matrix_world.to_3x3() @ Vector(rifle.forward)).normalized()
    check("barrel along the character's front (-Y)", fwd.dot(Vector((0, -1, 0))) > 0.999, fwd)
    check("rig plays the rifle's action", armory.current_action(rigify) == rifle.action, armory.current_action(rigify))
    check("rig action has no keys after assign", not has_keys(rifle.action))
    if RENDERS:
        render(os.path.join(OUT, "04_rigify_in_hand.png"), (2.6, -2.6, 1.6), (1.5, 0.0, 1.0), lens=40)
    # the weapon follows the hand
    before = rifle.root.matrix_world.copy()
    ik = rigify.pose.bones.get("hand_ik.R")
    ik.location = Vector((0.0, 0.0, 0.1)) + ik.location
    bpy.context.view_layer.update()
    hand2 = rigify.matrix_world @ rigify.pose.bones["DEF-hand.R"].matrix
    expected = hand2 @ hand.inverted() @ before
    check("weapon follows the moving hand", (rifle.root.matrix_world.translation - expected.translation).length < 1e-4,
          (rifle.root.matrix_world.translation, expected.translation))
    # switching hands keeps the weapon still
    for mode in ("LEFT", "FREE", "RIGHT"):
        now = rifle.root.matrix_world.copy()
        ok, message = rig.set_follow(scene, mode)
        bpy.context.view_layer.update()
        drift = max(abs(a - b) for ra, rb in zip(now, rifle.root.matrix_world) for a, b in zip(ra, rb))
        check("follow {} without a jump".format(mode), ok and drift < 1e-5, (message, drift))
    st.follow = "LEFT"
    bpy.context.view_layer.update()
    now = rifle.root.matrix_world.copy()
    ikl = rigify.pose.bones.get("hand_ik.L")
    ikl.location = Vector((0.05, 0.0, 0.0)) + ikl.location
    bpy.context.view_layer.update()
    check("Left Hand: weapon moves with the left hand", (rifle.root.matrix_world.translation - now.translation).length > 0.04)
    st.follow = "RIGHT"
    ok, message = rig.put_in_hand(scene)
    bpy.context.view_layer.update()
    pb = rigify.pose.bones["DEF-hand.R"]
    palm3 = palm_of(rigify, pb.name)
    check("Put Weapon in Hand again", ok and (rifle.root.matrix_world.translation - palm3).length < 1e-4, message)
    # the list switches the rig's action; the control and the weapon armature follow
    st.active_index = 1
    check("list switch puts the pistol action on the rig", armory.current_action(rigify) == pistol.action and
          armory.current_action(control) == pistol.action and visible(pistol.root) and not visible(rifle.root))
    # the user picks the rifle's action on the rig (Action Editor)
    armory.assign_action(rigify, rifle.action)
    armory.on_depsgraph_update(scene)
    flush_timers()
    check("Action Editor pick on the rig switches weapons", visible(rifle.root) and not visible(pistol.root) and
          armory.current_action(control) == rifle.action and armory.current_action(rifle.root) == rifle.action)
    # one action, one clip: keys on the rig and the control land in the same action, each in its own slot
    rigify.keyframe_insert('pose.bones["hand_ik.R"].location', frame=1)
    control.keyframe_insert('pose.bones["{}"].location'.format(common.CONTROL_BONE), frame=1)
    rifle.root.keyframe_insert('pose.bones["mag"].location', frame=1)
    if hasattr(rifle.action, "slots"):
        ids = sorted(s.identifier for s in rifle.action.slots)
        check("one action holds the rig, the control and the weapon parts (slots)",
              len(ids) == 3 and "OB" + rigify.name in ids and "OB" + control.name in ids, ids)

    # 7. Auto-Rig Pro rig (a real one appended from a project file)
    if ARP_FILE and os.path.isfile(ARP_FILE) and bpy.app.version < (5, 0, 0):
        print("  (the Auto-Rig Pro sample is a Blender 5.0 file: skipped on {})".format(bpy.app.version_string))
    elif ARP_FILE and os.path.isfile(ARP_FILE):
        with bpy.data.libraries.load(ARP_FILE, link=False) as (src, dst):
            dst.objects = [n for n in src.objects if n == ARP_OBJECT]
        arp = next((o for o in dst.objects if o is not None), None)
        if arp is not None:
            scene.collection.objects.link(arp)
            arp.location = (-1.5, 0.0, 0.0)
            bpy.context.view_layer.update()
            kind, right, left, root = rig.detect(arp)
            check("Auto-Rig Pro detected", kind == "ARP" and right == "hand.r" and left == "hand.l" and root == "c_traj",
                  (kind, right, left, root))
            ok, message = rig.assign(scene, arp)
            bpy.context.view_layer.update()
            pb = arp.pose.bones["hand.r"]
            palm = palm_of(arp, pb.name)
            hand = arp.matrix_world @ pb.matrix
            weapon = state.find_weapon(st, st.active_uid)[1]
            grip = weapon.root.matrix_world @ Vector(weapon.grip)
            check("Assign Rig (Auto-Rig Pro): grip in the hand.r palm", ok and (grip - palm).length < 1e-4,
                  (message, grip, palm))
            if RENDERS:
                render(os.path.join(OUT, "05_arp_in_hand.png"), (-0.6, -1.4, 1.9), tuple(hand.translation), lens=50)
        else:
            check("Auto-Rig Pro rig appended", False, ARP_OBJECT)

    # 8. Remove Rig
    ok, message = rig.remove(scene)
    bpy.context.view_layer.update()
    check("Remove Rig: weapons back at the origin, constraints gone",
          ok and rifle.root.matrix_world.translation.length < 1e-6 and
          not len(control.pose.bones[common.CONTROL_BONE].constraints), message)

    # 8b. A live request: addressed to this Blender's pid, picked up by the bridge's own polling (as in a Blender the
    # user has open with the file).
    folder = make_export("live1", "weapons", [
        {"index": 0, "name": "SM_TestCarbine", "asset": "/Game/Test/SM_TestCarbine.SM_TestCarbine",
         "parts": PISTOL_PARTS, "material_color": (0.2, 0.4, 0.2)}])
    live = {"format": "triaxis_armory_request", "version": 1, "id": "live1", "category": "weapons",
            "export_dir": folder, "blend_file": bpy.data.filepath, "create": False, "save_after": True,
            "target_pid": os.getpid(), "bridge_dir": BRIDGE}
    other = dict(live, id="live_other", target_pid=os.getpid() + 1)
    for request in (live, other):
        with open(os.path.join(BRIDGE, "Requests", request["id"] + ".json"), "w", encoding="utf-8") as handle:
            json.dump(request, handle)
    ta.bridge._take_requests()
    check("live request taken by its Blender", not os.path.exists(os.path.join(BRIDGE, "Requests", "live1.json"))
          and os.path.isfile(os.path.join(BRIDGE, "Results", "live1.json")))
    check("another Blender's request left alone", os.path.exists(os.path.join(BRIDGE, "Requests", "live_other.json")))
    check("live import arrived", state.find_weapon(st, "/Game/Test/SM_TestCarbine.SM_TestCarbine")[1] is not None)
    os.remove(os.path.join(BRIDGE, "Requests", "live_other.json"))

    # 8c. The panels draw and the buttons run (a stand-in layout records every call).
    class Layout:
        def __init__(self):
            self.calls = 0

        def __getattr__(self, name):
            def call(*args, **kwargs):
                self.calls += 1
                return self
            return call

        def __setattr__(self, name, value):
            object.__setattr__(self, name, value)

    from triaxis_armory import ui

    class Region:
        width = 600

    class Ctx:
        def __init__(self):
            self.scene = bpy.context.scene
            self.region = Region()
            self.preferences = bpy.context.preferences
            self.active_object = st.rig or st.control

    drawn = []
    for panel in (ui.TRIAXIS_PT_main, ui.TRIAXIS_PT_attachments, ui.TRIAXIS_PT_rig, ui.TRIAXIS_PT_help,
                  ui.TRIAXIS_PT_setup):
        fake = Layout()
        holder = type("P", (), {"layout": fake})()
        try:
            panel.draw(holder, Ctx())
            drawn.append(fake.calls > 0)
        except Exception as error:  # noqa: BLE001
            drawn.append(False)
            print("    draw failed:", panel.__name__, error)
    check("every panel draws", all(drawn), drawn)
    layer = scene.view_layers[0]
    with bpy.context.temp_override(scene=scene, view_layer=layer):
        results = [bpy.ops.triaxis_armory.unhide_all(), bpy.ops.triaxis_armory.show_active_only(),
                   bpy.ops.triaxis_armory.reset_attachments(),
                   bpy.ops.triaxis_armory.category_visibility(category="scopes", show=False),
                   bpy.ops.triaxis_armory.category_visibility(category="scopes", show=True)]
    check("buttons run", all(r == {"FINISHED"} for r in results), results)

    # 9. Save, reload, still works
    importer._save(BLEND)
    bpy.ops.wm.open_mainfile(filepath=BLEND)
    scene = bpy.context.scene
    st = state.get(scene)
    check("reloaded: armory kept", len(st.weapons) == 3 and len(st.attachments) == 7)
    rifle = state.find_weapon(st, "/Game/Test/SK_TestRifle.SK_TestRifle")[1]
    pistol = state.find_weapon(st, "/Game/Test/SM_TestPistol.SM_TestPistol")[1]
    armory.assign_action(st.control, pistol.action)
    armory.on_depsgraph_update(scene)
    flush_timers()
    check("reloaded: Action Editor switching still works", visible(pistol.root) and not visible(rifle.root))
    check("reloaded: no keys were added to the pistol action", not has_keys(pistol.action))


try:
    main()
except Exception:  # noqa: BLE001
    traceback.print_exc()
    RESULTS.append({"name": "test ran to the end", "ok": False, "detail": traceback.format_exc()})
passed = sum(1 for r in RESULTS if r["ok"])
with open(os.path.join(OUT, "report.json"), "w", encoding="utf-8") as handle:
    json.dump({"blender": bpy.app.version_string, "results": RESULTS}, handle, indent=1)
print("TRIAXIS TEST {} {}/{}".format("PASSED" if passed == len(RESULTS) else "FAILED", passed, len(RESULTS)))
sys.stdout.flush()
