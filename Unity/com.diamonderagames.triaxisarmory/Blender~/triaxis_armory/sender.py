# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Send to Unreal, Send to Unity: what the game view shows, as a ready Blueprint or prefab in an open project.

Blender writes one folder into the bridge (see bridge.py) and a request next to it; the Unreal or Unity editor with
TriaxisArmory that it is meant for takes the request, makes the assets and the Blueprint or prefab, and answers with a
result. The weapon in the hands says which engine: it goes back to where it came from.

    Sends/<id>/scene.json            what goes where (below)
    Sends/<id>/character.ckmesh      the character: rest pose, clean skeleton, skin weights
    Sends/<id>/textures/...          its images
    Sends/<id>/anim_<n>.ckanim       one animation each: the character's bones, or a weapon's own bones
    ToUnreal/<id>.json               the request: which Unreal (pid) takes which folder (ToUnity: which Unity)
    Unreals/<pid>.json               every open Unreal project with TriaxisArmory, every 2 s (Unitys: every Unity project)

The weapons and attachments themselves are not written: they are the project's own assets, which Blender only knows by
their asset path (Unreal) or GUID (Unity: "unity:..."). All places are rigid 4x4 matrices (row-major, metres, Blender axes)
in the character's own space (see character.py): ground at the origin, looking along -Y. A camera's matrix has X along its
view, Y to its left, Z up.

    .ckanim   b"CKAN" | uint32 version | uint32 header bytes | header (UTF-8 JSON: fps, frames, bones) |
              f32 frames * bones * 12: each bone's 3x4 matrix, row-major, in the character's space (a weapon's: in the
              weapon's), Blender bone axes, as in the .ckmesh header's bones. The last bone may be TA_Weapon: a weapon
              that moves in the hand. It is no bone of the character and holds the weapon's own matrix

A field of view is the horizontal one, in degrees; Unity's is the vertical one, so scene.json has the picture's "aspect" too.
"""

import json
import os
import struct
import time
import uuid

import bpy  # type: ignore
import numpy as np
from mathutils import Matrix, Vector  # type: ignore

from . import armory, bridge, character, common, rig, sights, state, view

STALE_SECONDS = 15.0
STILL_MOVE, STILL_TURN = 2.0e-4, 0.0015      # below this (metres, radians) a weapon counts as still in the hand
_PENDING = {}                                # id -> {"time", "what", "project", "folder", "engine"}
_STATUS = {"text": "", "ok": True}


class SendError(Exception):
    pass


# ---------------------------------------------------------------------------------------------------------------------
# The two engines and their open projects
# ---------------------------------------------------------------------------------------------------------------------
class Engine:
    def __init__(self, name, makes, needs, beats, requests, folder_property, images):
        self.name, self.makes, self.needs = name, makes, needs      # needs: the first version that takes sends
        self.beats, self.requests = beats, requests                 # folders of the bridge
        self.folder_property, self.images = folder_property, images
        self.seen, self.projects = 0.0, []


UNREAL = Engine("Unreal", "Blueprint", "1.3.2", "Unreals", "ToUnreal", "send_folder", (".png", ".jpg", ".jpeg", ".tga"))
UNITY = Engine("Unity", "prefab", "1.4.0", "Unitys", "ToUnity", "send_folder_unity", (".png", ".jpg", ".jpeg"))


def engine_of(uid):
    """The engine a weapon or attachment came from."""
    return UNITY if uid.startswith("unity:") else UNREAL


def engine(st):
    """The engine the weapon in the hands goes to."""
    return engine_of(st.active_uid or (st.weapons[0].uid if st.weapons else ""))


def projects(where, refresh=False):
    """The editors of this engine that somebody has open, with TriaxisArmory: [{pid, project, project_file, engine, plugin,
    time}], newest first. One that scripts or tests run without a window is not among them (it has no "takes_sends"):
    what it builds would look lost."""
    now = time.time()
    if not refresh and now - where.seen < 1.0:
        return where.projects
    found, folder = [], os.path.join(bridge.bridge_dir(), where.beats)
    try:
        names = os.listdir(folder)
    except OSError:
        names = []
    for name in names:
        if not name.endswith(".json"):
            continue
        path = os.path.join(folder, name)
        try:
            with open(path, encoding="utf-8") as handle:
                entry = json.load(handle)
            if now - os.path.getmtime(path) > STALE_SECONDS or not entry.get("pid") \
                    or not entry.get("takes_sends"):
                continue
        except (OSError, ValueError):
            continue
        found.append(entry)
    found.sort(key=lambda e: (-float(e.get("started", 0.0)), e.get("pid")))
    where.seen, where.projects = now, found
    return found


def label_of(entry):
    return "{} ({})".format(entry.get("project", "?"), entry["engine"]) if entry.get("engine") else entry.get("project", "?")


def folder_of(entry):
    """The project's folder: two projects can have one name."""
    return os.path.dirname(entry.get("project_file", "").replace("\\", "/"))


def pick(st):
    """The open project the button sends to: the one chosen in the panel, else the only or newest one."""
    found = projects(engine(st))
    for entry in found:
        if st.send_target and entry.get("project_file") == st.send_target:
            return entry
    return found[0] if found else None


# ---------------------------------------------------------------------------------------------------------------------
# Gathering
# ---------------------------------------------------------------------------------------------------------------------
def _flat(matrix):
    return [round(float(v), 9) for row in matrix for v in row]


# A camera's own axes turned into X = view, Y = left, Z = up.
_CAMERA_AXES = Matrix(((0.0, -1.0, 0.0, 0.0), (0.0, 0.0, 1.0, 0.0), (-1.0, 0.0, 0.0, 0.0), (0.0, 0.0, 0.0, 1.0)))


def _evaluate(scene):
    layer = common.view_layer_of(scene)
    layer.update()
    return layer.depsgraph


def write_animation(path, fps, frames, bones):
    """frames: [[Matrix per bone] per frame]."""
    block = np.array([[[m[r][c] for r in range(3) for c in range(4)] for m in row] for row in frames], np.float32)
    header = json.dumps({"format": "ckanim", "version": 1, "fps": fps, "frames": len(frames), "bones": bones},
                        separators=(",", ":")).encode("utf-8")
    with open(path, "wb") as handle:
        handle.write(b"CKAN")
        handle.write(struct.pack("<II", 1, len(header)))
        handle.write(header)
        handle.write(np.ascontiguousarray(block, "<f4").tobytes())


def _same_place(a, b):
    if (a.translation - b.translation).length > STILL_MOVE:
        return False
    return a.to_quaternion().rotation_difference(b.to_quaternion()).angle < STILL_TURN


def _frame_range(action):
    start, end = action.frame_range
    if action.use_frame_range:
        start, end = action.frame_start, action.frame_end
    return int(round(start)), max(int(round(start)), int(round(end)))


def weapon_actions(st, weapon, everything):
    """The actions of one weapon to send: the one that shows, or every one with keys."""
    shown = armory.current_action(armory.action_holder(bpy.context.scene))
    if armory.weapon_of_action(shown) != weapon.uid:
        shown = weapon.action
    if not everything:
        return [shown] if shown is not None else []
    mine = [a for a in bpy.data.actions if armory.weapon_of_action(a) == weapon.uid and armory.has_channels(a)]
    mine.sort(key=lambda a: (a != shown, a.name.lower()))
    return mine or ([shown] if shown is not None else [])


def _place_on_weapon(copy, weapon, depsgraph):
    """An attachment's matrix in the weapon's own (rest) space."""
    parent = copy.parent
    if parent == weapon.root and (copy.parent_type == "OBJECT" or (
            weapon.root.type == "ARMATURE" and copy.parent_bone == _root_bone_name(weapon.root))):
        if copy.parent_type == "OBJECT":
            return copy.matrix_parent_inverse @ copy.matrix_basis
        return armory.bone_rest_tail(weapon.root, copy.parent_bone) @ copy.matrix_parent_inverse @ copy.matrix_basis
    return sights.evaluated_world(weapon.root, depsgraph).inverted_safe() @ sights.evaluated_world(copy, depsgraph)


def _root_bone_name(armature_obj):
    return next((b.name for b in armature_obj.data.bones if b.parent is None), None)


def _attachments(scene, weapon, depsgraph):
    """(The switched-on attachments that were put on the weapon, how many still wait beside it, names of those that are
    of the other engine)."""
    from . import importer
    st = state.get(scene)
    library = {a.uid: a for a in st.attachments}
    entries, waiting, strangers = [], 0, []
    for copy in armory.attachment_copies(scene, weapon_uid=weapon.uid):
        attachment = library.get(copy.get(common.P_ATTACH))
        if attachment is None or not getattr(copy, "ta_enabled", True):
            continue
        if importer._at_auto_place(copy):
            waiting += 1
            continue
        if engine_of(attachment.uid) is not engine_of(weapon.uid):
            strangers.append(attachment.name)
            continue
        entries.append({"asset": attachment.uid, "name": attachment.name, "category": attachment.category,
                        "matrix": _flat(_place_on_weapon(copy, weapon, depsgraph))})
    return entries, waiting, strangers


class _Sampler:
    """Steps one action's frames and reads the character, the weapon and the camera."""

    def __init__(self, scene, skeleton, weapon, to_canonical_of, hand):
        self.scene, self.skeleton, self.weapon = scene, skeleton, weapon
        self.to_canonical_of, self.hand = to_canonical_of, hand

    def read(self, frame):
        scene, st = self.scene, state.get(self.scene)
        if frame is not None and scene.frame_current != frame:
            scene.frame_set(frame)
        depsgraph = _evaluate(scene)
        to_canonical = self.to_canonical_of(depsgraph)
        root = self.weapon.root.evaluated_get(depsgraph)
        world, parts = root.matrix_world, None
        if root.type == "ARMATURE":
            parts = [bone.matrix.copy() for bone in root.pose.bones]
            if engine_of(self.weapon.uid) is UNITY:
                # The first bone is the prefab's own root there: what it does, the whole weapon does.
                first = next((i for i, bone in enumerate(root.pose.bones) if bone.parent is None), 0)
                moved = parts[first] @ root.data.bones[root.pose.bones[first].name].matrix_local.inverted()
                world = world @ moved
                parts = [moved.inverted_safe() @ m for m in parts]
        result = {"weapon": to_canonical @ character.rigid(world)}
        if self.skeleton is not None:
            result["bones"] = self.skeleton.pose_matrices(st.rig.evaluated_get(depsgraph), to_canonical)
        if parts is not None:
            result["parts"] = parts
        if st.camera is not None and view.camera_keyed(scene):
            result["camera"] = st.camera.evaluated_get(depsgraph).matrix_basis.copy()
        return result


def _weapon_rest(root):
    return [root.data.bones[b.name].matrix_local.copy() for b in root.pose.bones] if root.type == "ARMATURE" else []


def gather(scene, folder, options, progress=None):
    """Writes the send folder. Returns (the scene description, messages). The scene is put back as it was."""
    st = state.get(scene)
    messages = []
    if state.find_weapon(st, st.active_uid)[1] is None:
        raise SendError("There is no weapon to send: export one from Unreal or Unity into this file first.")
    rig_obj = st.rig if st.rig is not None and scene.objects.get(st.rig.name) is not None else None
    if rig_obj is not None and rig_obj.mode == "EDIT":
        raise SendError("Leave Edit Mode on {} first (Tab).".format(rig_obj.name))
    where = engine(st)
    os.makedirs(folder, exist_ok=True)
    was = {"frame": scene.frame_current, "sub": scene.frame_subframe, "uid": st.active_uid,
           "action": armory.current_action(armory.action_holder(scene)), "camera": scene.camera, "on": view.is_on(scene),
           "aim": st.aim, "had_camera": st.camera is not None}
    depsgraph = _evaluate(scene)

    def to_canonical_of(graph):
        if rig_obj is not None:
            return character.canonical(rig_obj, st.hand_r, st.hand_l, graph)
        return Matrix.Identity(4)
    if rig_obj is None:
        weapon = state.find_weapon(st, st.active_uid)[1]
        turn = Vector(weapon.forward).rotation_difference(Vector((0.0, -1.0, 0.0))).to_matrix().to_4x4()

        def to_canonical_of(_graph):   # noqa: F811  (no character: the weapon looks along -Y)
            return turn
    to_canonical = to_canonical_of(depsgraph)
    description = {"format": "triaxis_armory_send", "version": 1, "blend_file": bpy.data.filepath,
                   "name": options["name"], "folder": options["folder"], "view": options["view"].lower(),
                   "fps": scene.render.fps / max(scene.render.fps_base, 1e-6), "aspect": round(view.aspect(scene), 6),
                   "blender": bpy.app.version_string, "addon": ".".join(map(str, common.ADDON_VERSION)),
                   "character": None, "weapons": []}

    skeleton = None
    if rig_obj is not None and options["character"]:
        meshes = character.character_meshes(scene, rig_obj)
        if meshes:
            weighted = character.weighted_bones(meshes, rig_obj)
            keep = [b for b in (st.hand_r, st.hand_l, view.head_bone(rig_obj)) if b]
            skeleton = character.Skeleton(rig_obj, weighted, keep, st.hand_r, st.hand_l)
            materials = character.Materials(os.path.join(folder, "textures"), where.images)
            data = character.build_mesh(scene, rig_obj, meshes, skeleton, to_canonical, materials)
            from . import ckmesh
            ckmesh.write(os.path.join(folder, "character.ckmesh"), data)
            biggest = max(meshes, key=lambda m: len(m[0].data.vertices))[0]
            description["character"] = {
                "name": character.unreal_bone_name(biggest.name), "mesh_file": "character.ckmesh",
                "rig": rig_obj.name, "rig_type": st.rig_type, "materials": materials.entries,
                "hand_r": skeleton.name_of(st.hand_r), "hand_l": skeleton.name_of(st.hand_l),
                "head": skeleton.name_of(view.head_bone(rig_obj)), "meshes": [m[0].name for m in meshes]}
        else:
            messages.append("{} has no visible mesh of its own, so the {} has no character: only the camera, the "
                            "weapons and attachments.".format(rig_obj.name, where.makes))

    weapons = list(st.weapons) if options["all_weapons"] else [state.find_weapon(st, st.active_uid)[1]]
    others = [w.name for w in weapons if engine_of(w.uid) is not where]
    uids = [w.uid for w in weapons if w.root is not None and engine_of(w.uid) is where]
    uids.sort(key=lambda u: u != was["uid"])                     # the shown weapon first
    counter, left_out, strangers = 0, [], []
    try:
        if not was["on"]:
            _quiet_camera(scene)
        for number, uid in enumerate(uids):
            if progress is not None:
                progress(number, len(uids))
            entry, counter, waiting, strange = _gather_weapon(scene, uid, was, skeleton, to_canonical_of, options, folder,
                                                              counter)
            description["weapons"].append(entry)
            strangers += strange
            if waiting:
                left_out.append("{} on {}".format(waiting, entry["name"]))
    finally:
        _restore(scene, was)
    if left_out:
        messages.append("Attachments still beside their weapon were left out: {}. Move them onto the weapon to send them."
                        .format(", ".join(left_out)))
    if others or strangers:
        messages.append("Not from {}, so left out: {}.".format(where.name, ", ".join(others + sorted(set(strangers)))))
    with open(os.path.join(folder, "scene.json"), "w", encoding="utf-8") as handle:
        json.dump(description, handle, indent=1)
    return description, messages


def _quiet_camera(scene):
    """The game view on for the measuring (no 3D View changes its picture)."""
    st = state.get(scene)
    st.previous_camera = scene.camera
    _holder, camera = view._ensure_objects(scene)
    scene.camera = camera
    view.apply(scene)


def _restore(scene, was):
    st = state.get(scene)
    armory.UPDATING = True
    try:
        if was["action"] is not None:
            armory.assign_action(armory.action_holder(scene), was["action"])
    finally:
        armory.UPDATING = False
    armory.activate_weapon(scene, was["uid"])
    if scene.frame_current != was["frame"] or scene.frame_subframe != was["sub"]:
        scene.frame_set(was["frame"], subframe=was["sub"])
    view._set(st, "aim", was["aim"])
    if was["on"]:
        view.refresh(scene)
    else:
        scene.camera = was["camera"]
        if not was["had_camera"]:
            for obj in (st.camera, st.camera_rig):
                if obj is not None:
                    data = obj.data
                    bpy.data.objects.remove(obj, do_unlink=True)
                    if data is not None and not data.users:
                        bpy.data.cameras.remove(data)
    _evaluate(scene)


def _gather_weapon(scene, uid, was, skeleton, to_canonical_of, options, folder, counter):
    """(One weapon's entry of the scene description, the next animation's number, how many attachments wait beside it, the
    names of those of the other engine)."""
    st = state.get(scene)
    if uid != st.active_uid:
        armory.activate_weapon(scene, uid)
    weapon = state.find_weapon(st, uid)[1]
    actions = weapon_actions(st, weapon, options["all_actions"])
    shown = uid == was["uid"]
    if actions and armory.current_action(armory.action_holder(scene)) != actions[0]:
        _play(scene, actions[0])
    # The place it is measured at: the frame on the screen for the shown weapon, its action's first frame for others.
    reference = was["frame"] if shown else (_frame_range(actions[0])[0] if actions else was["frame"])
    if scene.frame_current != reference:
        scene.frame_set(reference)
    depsgraph = _evaluate(scene)
    hip, aimed, aim, hip_fov, aimed_fov = view.poses(scene)
    space = view._space_world(scene, depsgraph)
    to_canonical = to_canonical_of(depsgraph)
    local = Matrix.Identity(4)
    if st.camera is not None and not view.camera_keyed(scene):
        local = st.camera.matrix_basis.copy()                     # moved by hand: part of the view
    hip_view = to_canonical @ space @ hip @ local
    aimed_view = to_canonical @ space @ aimed @ local if aimed is not None else None

    hand = ""
    if skeleton is not None:
        mode = st.follow if st.follow in ("RIGHT", "LEFT") else "RIGHT"
        hand = st.hand_r if mode == "RIGHT" else st.hand_l
        hand = hand if hand in skeleton.index else ""
    sampler = _Sampler(scene, skeleton, weapon, to_canonical_of, hand)
    base = sampler.read(None)
    place = base["weapon"]
    rest = _weapon_rest(weapon.root)

    clips = []
    for action in actions:
        if armory.current_action(armory.action_holder(scene)) != action:
            _play(scene, action)
        start, end = _frame_range(action)
        frames = [sampler.read(f) for f in range(start, end + 1)]
        clips.append((action, frames))
    if actions and armory.current_action(armory.action_holder(scene)) != actions[0]:
        _play(scene, actions[0])

    attachments, waiting, strangers = _attachments(scene, weapon, depsgraph)
    entry = {"asset": weapon.uid, "name": weapon.name, "matrix": _flat(place), "hand": "", "hand_matrix": None,
             "scale": [round(float(v), 6) for v in sights.evaluated_world(weapon.root, depsgraph).to_scale()],
             "forward": [float(v) for v in weapon.forward], "up": [float(v) for v in weapon.up],
             "grip": [float(v) for v in weapon.grip],
             "parts": [o.get(common.P_ASSET) for o in weapon.root.children if o.get(common.P_ROLE) == "weapon_part"],
             "attachments": attachments,
             "hip_view": _flat(hip_view @ _CAMERA_AXES), "hip_fov": round(float(hip_fov), 3),
             "aimed_view": _flat(aimed_view @ _CAMERA_AXES) if aimed_view is not None else None,
             "aimed_fov": round(float(aimed_fov), 3), "sight": aim.name if aim is not None else "", "animations": []}
    bones = None
    moves = False
    if skeleton is not None:
        bones = [name for name, _b, _p in skeleton.bones]
        if hand:
            index = skeleton.index[hand]
            rel = character.rigid(base["bones"][index]).inverted() @ place
            entry["hand"] = skeleton.name_of(hand)
            entry["hand_matrix"] = _flat(rel)
            moves = any(not _same_place(character.rigid(f["bones"][index]).inverted() @ f["weapon"], rel)
                        for _a, frames in clips for f in frames)
        else:
            moves = True
    entry["weapon_moves"] = moves
    steady = not any(len(frames) > 1 for _a, frames in clips)
    if skeleton is not None and not clips:
        clips = [(None, [base])]                                 # posed, never keyed: the pose is still the animation
    for action, frames in clips:
        name = action.name if action is not None else weapon.name
        clip = {"name": character.unreal_bone_name(name), "frames": len(frames), "file": "", "weapon_file": ""}
        if action is not None and not armory.has_channels(action) and len(frames) == 1:
            frames = [base]                                      # an empty action: what is on the screen
        if skeleton is not None:
            rows = []
            for frame in frames:
                fix = Matrix.Identity(4)
                if "camera" in frame:                            # the camera's own movement, seen as the arms moving
                    pose = hip_view
                    fix = pose @ frame["camera"].inverted() @ pose.inverted()
                row = [fix @ m for m in frame["bones"]]
                if moves:
                    row.append(fix @ frame["weapon"])
                rows.append(row)
            clip["file"] = "anim_{}.ckanim".format(counter)
            counter += 1
            write_animation(os.path.join(folder, clip["file"]), scene.render.fps / max(scene.render.fps_base, 1e-6), rows,
                            bones + (["TA_Weapon"] if moves else []))
        if rest and any(not _same_place(m, r) or (m.to_scale() - r.to_scale()).length > 1e-3
                        for f in frames for m, r in zip(f["parts"], rest)):
            clip["weapon_file"] = "anim_{}.ckanim".format(counter)
            counter += 1
            write_animation(os.path.join(folder, clip["weapon_file"]),
                            scene.render.fps / max(scene.render.fps_base, 1e-6), [f["parts"] for f in frames],
                            [b.name for b in weapon.root.pose.bones])
        if clip["file"] or clip["weapon_file"]:
            entry["animations"].append(clip)
    entry["steady"] = steady
    return entry, counter, waiting, strangers


def _play(scene, action):
    armory.UPDATING = True
    try:
        armory.assign_action(armory.action_holder(scene), action)
        armory.sync_actions(scene)
    finally:
        armory.UPDATING = False
    _evaluate(scene)


# ---------------------------------------------------------------------------------------------------------------------
# Sending
# ---------------------------------------------------------------------------------------------------------------------
def new_id():
    return "{}-{}".format(time.strftime("%Y%m%d-%H%M%S"), uuid.uuid4().hex[:6])


def options_of(scene):
    st = state.get(scene)
    name = common.safe_file_name(st.send_name.strip()) if st.send_name.strip() else default_name(scene)
    where = engine(st)
    top = "Assets" if where is UNITY else "/Game"
    folder = "/".join(p.strip() for p in getattr(st, where.folder_property).replace("\\", "/").split("/") if p.strip())
    folder = folder if where is UNITY else "/" + folder
    if folder != top and not folder.startswith(top + "/"):
        folder = top + "/" + (folder.strip("/") or "TriaxisArmory")
    kind = st.send_view
    if kind == "AUTO":
        kind = "FULL_BODY" if _whole_body(scene) else "FIRST_PERSON"
    return {"name": name, "folder": folder, "view": kind, "all_weapons": st.send_weapons == "ALL",
            "all_actions": st.send_actions == "ALL", "character": True}


def default_name(scene):
    st = state.get(scene)
    prefix = "" if engine(st) is UNITY else "BP_"
    if st.rig is not None:
        return prefix + character.unreal_bone_name(st.rig.name.replace("Rig_", "").replace("rig_", "") or "Character") \
            + "_Weapons"
    return prefix + "Weapons"


def _whole_body(scene):
    """The rig's shown mesh has legs: more of it is under the hips than an arms-only mesh has."""
    st = state.get(scene)
    if st.rig is None:
        return False
    meshes = character.character_meshes(scene, st.rig)
    if not meshes:
        return False
    names = ("thigh", "upleg", "upperleg", "calf", "foot", "leg")
    for obj, _bone in meshes:
        groups = {g.index for g in obj.vertex_groups if any(n in g.name.lower() for n in names)
                  and st.rig.data.bones.get(g.name) is not None}
        if not groups:
            continue
        step = max(1, len(obj.data.vertices) // 4000)
        verts = obj.data.vertices
        if any(entry.group in groups and entry.weight > 0.3 for i in range(0, len(verts), step)
               for entry in verts[i].groups):
            return True
    return False


def send(scene, entry, progress=None):
    """Writes the scene and asks the open project `entry` to build it. Returns (id, messages)."""
    where = engine(state.get(scene))
    request_id = new_id()
    folder = os.path.join(bridge.bridge_dir(), "Sends", request_id)
    options = options_of(scene)
    try:
        description, messages = gather(scene, folder, options, progress)
    except Exception:
        import shutil
        shutil.rmtree(folder, ignore_errors=True)
        raise
    bridge._write_json(os.path.join(bridge.bridge_dir(), where.requests, request_id + ".json"), {
        "format": "triaxis_armory_to_" + where.name.lower(), "version": 1, "id": request_id, "target_pid": int(entry["pid"]),
        "folder": folder, "bridge_dir": bridge.bridge_dir(), "time": time.time()})
    what = "{} weapon(s)".format(len(description["weapons"]))
    _PENDING[request_id] = {"time": time.time(), "what": what, "project": label_of(entry), "folder": folder_of(entry),
                            "engine": where.name}
    _STATUS.update(text="Sent to {}: building the {}...".format(label_of(entry), where.makes), ok=True)
    if not bpy.app.background and not bpy.app.timers.is_registered(_wait):
        bpy.app.timers.register(_wait, first_interval=0.5, persistent=True)
    return request_id, messages


def take_result(request_id):
    """The engine's answer to a send (dict), or None while it is working."""
    path = os.path.join(bridge.bridge_dir(), "Results", request_id + ".json")
    if not os.path.isfile(path):
        return None
    try:
        def read():
            with open(path, encoding="utf-8") as handle:
                return json.load(handle)
        result = bridge._retry(read, 1.0)
        os.remove(path)
        return result
    except (OSError, ValueError):
        return None


def _wait():
    for request_id in list(_PENDING):
        result = take_result(request_id)
        waited = time.time() - _PENDING[request_id]["time"]
        if result is None:
            if waited > 900.0:
                name = _PENDING.pop(request_id)["engine"]
                _STATUS.update(text="{} has not answered. Is it busy or closed?".format(name), ok=False)
            continue
        folder = _PENDING.pop(request_id).get("folder", "")
        lines = [result.get("summary", "")]
        if result.get("ok") and folder:
            lines.append("Project: " + folder)
        _STATUS.update(text=" ".join(lines), ok=bool(result.get("ok")))
        common.log(_STATUS["text"])
        from . import ui
        ui.show_lines(lines + list(result.get("messages", [])), bool(result.get("ok")))
        common.tag_redraw_all()
    return 0.5 if _PENDING else None


def status():
    return _STATUS["text"], _STATUS["ok"], bool(_PENDING)


def clean_old(days=2.0):
    """Old send folders nobody needs any more."""
    import shutil
    folder = os.path.join(bridge.bridge_dir(), "Sends")
    try:
        names = os.listdir(folder)
    except OSError:
        return
    for name in names:
        path = os.path.join(folder, name)
        try:
            if time.time() - os.path.getmtime(path) > days * 86400.0:
                shutil.rmtree(path, ignore_errors=True)
        except OSError:
            pass
