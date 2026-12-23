# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""The game view: a camera that shows the weapon the way a player sees it, at the hip and aimed in.

Two objects, both TriaxisArmory's:
  TA_CameraRig   an empty that hangs on the character's armature object (so it goes where the character goes). Its place
                 is the view: at the character's eyes at the hip, on the line of the sights aimed in, and anywhere
                 between with the Aim slider. Only TriaxisArmory moves it.
  TA_Camera      the camera, a child of it. It is the user's: move it, rotate it, key it (its keys go into the weapon's
                 action, in the camera's own slot).

The aimed view is held: it is taken once per weapon and sight, from the pose of the frame that is showing, and then stays
where it is, as a game's camera does, so recoil and sway show as movement of the weapon. Moving the scope on the weapon,
another scope, or Put Weapon in Hand takes it again; so does Re-aim.

Nothing here writes while Blender evaluates the scene or while the user drags something: only the panel's sliders and
buttons do, and a slow timer that notices a scope that was moved or switched.
"""

import math

import bpy  # type: ignore
from bpy.app.handlers import persistent  # type: ignore
from mathutils import Matrix, Vector  # type: ignore

from . import armory, common, sights, state

RIG_OBJECT = "TA_CameraRig"
CAMERA_OBJECT = "TA_Camera"
ROLE_RIG, ROLE_CAMERA = "camera_rig", "camera"
DEFAULT_FOV = 90.0
AIMED_FOV = 0.85            # the aimed view's angle against the hip's, until the user sets it
TIMER_SECONDS = 0.4
UPDATING = False
_WATCH = {}                 # scene name -> what the timer saw last
_INFO = {}                  # scene name -> {"how": text, "label": text, "missing": text}
_DRAW = {"handle": None, "error": ""}

DOT_RGBA = (1.0, 0.0, 0.0, 1.0)
DOT_EDGE_RGBA = (0.0, 0.0, 0.0, 0.6)
DOT_RADIUS = 4.0


# ---------------------------------------------------------------------------------------------------------------------
# The two objects
# ---------------------------------------------------------------------------------------------------------------------
def is_on(scene):
    st = state.get(scene)
    return st.camera is not None and scene.camera == st.camera


def _alive(scene, obj):
    return obj is not None and obj.name in bpy.data.objects and scene.objects.get(obj.name) is not None


def _ensure_objects(scene):
    st = state.get(scene)
    collection = common.controls_collection(scene)
    holder = st.camera_rig if st.camera_rig is not None and st.camera_rig.name in bpy.data.objects else None
    if holder is None:
        holder = bpy.data.objects.new(RIG_OBJECT, None)
        holder[common.P_ROLE] = ROLE_RIG
        holder.empty_display_type = "PLAIN_AXES"
        holder.empty_display_size = 0.02
        holder.hide_select = True
        st.camera_rig = holder
    if scene.objects.get(holder.name) is None:
        common.link_only(holder, collection)
    camera = st.camera if st.camera is not None and st.camera.name in bpy.data.objects else None
    if camera is None:
        data = bpy.data.cameras.new(CAMERA_OBJECT)
        data.sensor_fit = "HORIZONTAL"
        data.clip_start = 0.005
        data.clip_end = 1000.0
        data.show_passepartout = True
        data.passepartout_alpha = 0.6
        data.display_size = 0.05
        camera = bpy.data.objects.new(CAMERA_OBJECT, data)
        camera[common.P_ROLE] = ROLE_CAMERA
        st.camera = camera
    if scene.objects.get(camera.name) is None:
        common.link_only(camera, collection)
    if camera.parent != holder:
        camera.parent = holder
        camera.parent_type = "OBJECT"
        camera.matrix_parent_inverse = Matrix.Identity(4)
    space = _space(scene)
    if holder.parent != space:
        holder.parent = space
        holder.matrix_parent_inverse = Matrix.Identity(4)
    return holder, camera


def _space(scene):
    """What the view hangs on: the assigned rig's armature object, else nothing (the weapons sit at the origin)."""
    st = state.get(scene)
    return st.rig if _alive(scene, st.rig) else None


def _rigid(matrix):
    loc, rot, _scale = matrix.decompose()
    return Matrix.LocRotScale(loc, rot, Vector((1.0, 1.0, 1.0)))


def _space_world(scene, depsgraph=None):
    space = _space(scene)
    if space is None:
        return Matrix.Identity(4)
    return _rigid(sights.evaluated_world(space, depsgraph) if depsgraph is not None else space.matrix_world)


def _flat(matrix):
    return [float(matrix[r][c]) for r in range(4) for c in range(4)]


def _matrix(values):
    return Matrix((values[0:4], values[4:8], values[8:12], values[12:16]))


# ---------------------------------------------------------------------------------------------------------------------
# The hip view
# ---------------------------------------------------------------------------------------------------------------------
_NOT_THE_HEAD = ("end", "nub", "tip", "top", "ik", "fk", "target", "pole", "mch", "org", "tweak", "ctrl", "control",
                 "ref", "twist", "helper", "scale", "vis", "socket", "attach", "light", "gear", "helmet", "mask")


def head_bone(rig_obj):
    """The character's head bone by name (deform bones first, then the shortest name), or ''."""
    from . import rig
    best, best_key = "", None
    for bone in rig_obj.data.bones:
        tokens = rig._tokens(bone.name)
        if "head" not in tokens or any(t.startswith(_NOT_THE_HEAD) for t in tokens if t != "head"):
            continue
        key = (0 if bone.use_deform else 1, len(tokens), len(bone.name), bone.name)
        if best_key is None or key < best_key:
            best, best_key = bone.name, key
    return best


def eye_point(scene):
    """(eye position, forward, up) in the world for the hip view: the character's eyes; without a rig, where a shooter's
    eyes are for a weapon held at the hip."""
    from . import rig
    st = state.get(scene)
    rig_obj = _space(scene)
    if rig_obj is None:
        index, weapon = state.find_weapon(st, st.active_uid)
        if weapon is None:
            return Vector((0.0, 0.0, 0.0)), Vector((0.0, -1.0, 0.0)), Vector((0.0, 0.0, 1.0))
        forward, up = Vector(weapon.forward).normalized(), Vector(weapon.up).normalized()
        right = forward.cross(up).normalized()
        return Vector(weapon.grip) - forward * 0.36 + up * 0.17 - right * 0.11, forward, up
    forward, up = rig.character_frame(rig_obj, st.hand_r, st.hand_l)
    world = rig_obj.matrix_world
    arm = _forearm_length(rig_obj, st) or 0.27     # a person's forearm: what the head's size is measured by
    head = head_bone(rig_obj)
    if head:
        joint = world @ rig_obj.pose.bones[head].head
        return joint + up * (0.36 * arm) + forward * (0.38 * arm), forward, up
    shoulders = [_top_of_arm(rig_obj, name) for name in (st.hand_r, st.hand_l)]
    shoulders = [world @ p for p in shoulders if p is not None]
    if shoulders:
        middle = sum(shoulders, Vector()) / len(shoulders)
        return middle + up * (0.85 * arm) + forward * (0.45 * arm), forward, up
    return world.translation + up * 1.62, forward, up


def _forearm_length(rig_obj, st):
    from . import rig
    bone = rig_obj.data.bones.get(st.hand_r) or rig_obj.data.bones.get(st.hand_l)
    if bone is None:
        return None
    vector = rig._forearm(bone)
    if vector is None:
        return None
    return (rig_obj.matrix_world.to_3x3() @ vector).length or None


def _top_of_arm(rig_obj, hand):
    """The shoulder joint (armature space, posed) above a hand: two arm bones up the chain."""
    pose_bone = rig_obj.pose.bones.get(hand) if hand else None
    if pose_bone is None:
        return None
    steps = 0
    while pose_bone.parent is not None and steps < 2:
        pose_bone = pose_bone.parent
        steps += 1
    return pose_bone.head.copy() if steps else None


def aspect(scene):
    """The picture's width over its height."""
    render = scene.render
    return (render.resolution_x * render.pixel_aspect_x) / max(1.0, render.resolution_y * render.pixel_aspect_y)


def _horizontal_fov(camera_data, scene):
    """A camera's horizontal field of view in degrees for the scene's picture shape."""
    shape = aspect(scene)
    if camera_data.type != "PERSP":
        return DEFAULT_FOV
    fit = camera_data.sensor_fit
    if fit == "VERTICAL" or (fit == "AUTO" and shape < 1.0):
        return math.degrees(2.0 * math.atan(math.tan(camera_data.angle_y * 0.5 if fit == "VERTICAL"
                                                     else camera_data.angle * 0.5) * shape))
    return math.degrees(camera_data.angle_x if fit == "HORIZONTAL" else camera_data.angle)


def _users_camera(scene):
    """The scene's own camera (not TriaxisArmory's), or None."""
    st = state.get(scene)
    camera = scene.camera
    if camera is None or camera == st.camera:
        camera = st.previous_camera
    if camera is None or camera == st.camera or camera.type != "CAMERA" or not _alive(scene, camera):
        return None
    return camera


def _take_hip(scene, depsgraph):
    """The hip view's starting place: the scene's own camera when it already looks out of the character's eyes, else the
    eyes found on the rig."""
    st = state.get(scene)
    eye, forward, up = eye_point(scene)
    own = _users_camera(scene)
    how = "the character's eyes" if _space(scene) is not None else "a shooter's eyes"
    pose = sights.camera_matrix(eye, forward, up)
    if own is not None:
        world = _rigid(sights.evaluated_world(own, depsgraph))
        looks = -(world.to_3x3() @ Vector((0.0, 0.0, 1.0)))
        if (world.translation - eye).length < 0.6 and looks.dot(forward) > 0.7:
            pose, how = world, own.name
            if not st.fov_set:
                _set(st, "fov", max(5.0, min(170.0, _horizontal_fov(own.data, scene))))
    st.hip_matrix = _flat(_space_world(scene, depsgraph).inverted() @ pose)
    st.hip_from = how
    st.hip_space = st.rig.name if _space(scene) is not None else ""
    st.hip_set = True


def _set(owner, name, value):
    """Sets a property without its update callback placing the camera again."""
    global UPDATING
    before, UPDATING = UPDATING, True
    try:
        setattr(owner, name, value)
    finally:
        UPDATING = before


# ---------------------------------------------------------------------------------------------------------------------
# The aimed view
# ---------------------------------------------------------------------------------------------------------------------
def find_aim(weapon, sight):
    return next((a for a in weapon.aims if a.sight == sight), None) if weapon is not None else None


def current_aim(scene):
    """(weapon, its aimed values for the sight in use or None): what the panel shows. Reads only."""
    st = state.get(scene)
    weapon = state.find_weapon(st, st.active_uid)[1]
    return weapon, find_aim(weapon, st.sight_in_use)


def _line_signature(weapon, line, depsgraph):
    """Where the line runs on the weapon itself: changes when the sight is moved or turned on it, not when the weapon is
    animated."""
    inverse = _rigid(sights.evaluated_world(weapon.root, depsgraph)).inverted()
    rear = inverse @ line["rear"]
    direction = inverse.to_3x3() @ line["dir"]
    return [*rear, *direction]


def _take_aim(scene, weapon, line, aim, depsgraph):
    frame = sights.aimed_matrix(line, 0.0)
    aim.matrix = _flat(_space_world(scene, depsgraph).inverted() @ frame)
    aim.signature = _line_signature(weapon, line, depsgraph)
    aim.held = True


def _offset(distance_cm, height_cm, side_cm):
    """Camera space: back is +Z, up +Y, right +X."""
    return Matrix.Translation(Vector((side_cm, height_cm, distance_cm)) * 0.01)


def forget_aims(scene, weapon=None):
    """The weapon sits differently in the hand now: its aimed views are taken again when they are next shown."""
    st = state.get(scene)
    for entry in ([weapon] if weapon is not None else st.weapons):
        for aim in entry.aims:
            aim.held = False


def _ensure_aim(scene, weapon, line, depsgraph, reaim):
    st = state.get(scene)
    aim = find_aim(weapon, line["sight"])
    if aim is None:
        aim = weapon.aims.add()
        aim.sight = line["sight"]
        aim.name = line["label"]
        _set(aim, "distance", round(sights.eye_distance(weapon, line, depsgraph) * 100.0, 1))
        _set(aim, "fov", round(st.fov * AIMED_FOV, 1))
    if aim.name != line["label"]:
        aim.name = line["label"]
    moved = False
    if aim.held:
        now = _line_signature(weapon, line, depsgraph)
        old = list(aim.signature)
        moved = max(abs(a - b) for a, b in zip(now[:3], old[:3])) > 2.0e-4 or \
            Vector(now[3:]).dot(Vector(old[3:])) < 0.999995
    if reaim or moved or not aim.held:
        _take_aim(scene, weapon, line, aim, depsgraph)
    return aim


def poses(scene, reaim=False):
    """(hip, aimed or None, aim entry or None, hip fov, aimed fov): the two views in the space the view hangs on."""
    st = state.get(scene)
    layer = common.view_layer_of(scene)
    layer.update()
    depsgraph = layer.depsgraph
    space_name = st.rig.name if _space(scene) is not None else ""
    if not st.hip_set or st.hip_space != space_name:
        if st.hip_set:
            forget_aims(scene)
        _take_hip(scene, depsgraph)
    weapon = state.find_weapon(st, st.active_uid)[1]
    hip = _matrix(st.hip_matrix)
    if weapon is None:
        return hip, None, None, st.fov, st.fov
    hip = hip @ _offset(weapon.hip_distance, weapon.hip_height, weapon.hip_side)
    line = sights.line_of(scene, weapon, depsgraph)
    if line is None:
        _INFO[scene.name] = {"how": "", "label": "", "missing": "{} has no mesh to aim".format(weapon.name)}
        return hip, None, None, st.fov, st.fov
    if st.sight_in_use != line["sight"]:
        st.sight_in_use = line["sight"]
    aim = _ensure_aim(scene, weapon, line, depsgraph, reaim)
    _INFO[scene.name] = {"how": line["how"], "label": line["label"], "missing": "", "tube": line["tube"]}
    aimed = _matrix(aim.matrix) @ _offset(aim.distance, aim.height, aim.side)
    return hip, aimed, aim, st.fov, aim.fov


def blend(hip, aimed, amount):
    if aimed is None or amount <= 0.0:
        return hip.copy()
    if amount >= 1.0:
        return aimed.copy()
    loc0, rot0, _ = hip.decompose()
    loc1, rot1, _ = aimed.decompose()
    return Matrix.LocRotScale(loc0.lerp(loc1, amount), rot0.slerp(rot1, amount), Vector((1.0, 1.0, 1.0)))


def _close(a, b, eps_move=1.0e-6, eps_turn=1.0e-6):
    return all(abs(a[i][j] - b[i][j]) <= (eps_move if j == 3 else eps_turn) for i in range(3) for j in range(4))


def apply(scene, reaim=False):
    """Puts the view where the sliders say. Returns True when the game view is on."""
    global UPDATING
    if UPDATING or not is_on(scene):
        return False
    before, UPDATING = UPDATING, True
    try:
        st = state.get(scene)
        holder, camera = _ensure_objects(scene)
        hip, aimed, _aim, hip_fov, aimed_fov = poses(scene, reaim)
        pose = blend(hip, aimed, st.aim)
        space = _space(scene)
        if space is not None:
            pose = space.matrix_world.inverted_safe() @ _rigid(space.matrix_world) @ pose
        if not _close(holder.matrix_basis, pose, 1.0e-6, 1.0e-6):
            holder.matrix_basis = pose
        amount = st.aim if aimed is not None else 0.0
        fov = hip_fov + (aimed_fov - hip_fov) * amount
        data = camera.data
        if data.sensor_fit != "HORIZONTAL":
            data.sensor_fit = "HORIZONTAL"
        if abs(math.degrees(data.angle_x) - fov) > 1.0e-3:
            data.angle_x = math.radians(max(1.0, min(175.0, fov)))
        _WATCH[scene.name] = _watch_key(scene)
    finally:
        UPDATING = before
    common.tag_redraw_all()
    return True


def refresh(scene):
    """After something the view depends on changed (weapon, scope, rig). Never raises."""
    try:
        apply(scene)
    except Exception as error:  # noqa: BLE001  (the view is a help; it must not stop what the user did)
        common.log("game view: {}".format(error))


# ---------------------------------------------------------------------------------------------------------------------
# On and off
# ---------------------------------------------------------------------------------------------------------------------
def enable(scene, context=None):
    st = state.get(scene)
    if st.camera is None or scene.camera != st.camera:
        st.previous_camera = scene.camera
    deleted = st.camera is not None and not _alive(scene, st.camera)
    _holder, camera = _ensure_objects(scene)
    if deleted and not camera_keyed(scene):
        camera.matrix_basis = Matrix.Identity(4)
    if st.previous_camera == camera:
        st.previous_camera = None
    scene.camera = camera
    armory.UPDATING = True
    try:
        armory.sync_actions(scene)
    finally:
        armory.UPDATING = False
    apply(scene)
    look_through(context, scene)


def disable(scene):
    st = state.get(scene)
    camera = st.camera
    back = st.previous_camera if _alive(scene, st.previous_camera) else None
    scene.camera = back
    for screen in bpy.data.screens:
        for area in screen.areas:
            if area.type != "VIEW_3D":
                continue
            space = area.spaces.active
            if space.use_local_camera and space.camera == camera:
                space.camera = back
            if back is None and space.region_3d is not None and space.region_3d.view_perspective == "CAMERA":
                space.region_3d.view_perspective = "PERSP"


def _view_camera(space, scene):
    return space.camera if space.use_local_camera and space.camera is not None else scene.camera


def is_seen(context, scene):
    """A 3D View of this window looks through the game camera (True as well where there is no window to ask)."""
    screen = getattr(context, "screen", None)
    if screen is None:
        return True
    camera = state.get(scene).camera
    for area in screen.areas:
        if area.type == "VIEW_3D":
            space = area.spaces.active
            if space.region_3d is not None and space.region_3d.view_perspective == "CAMERA" \
                    and _view_camera(space, scene) == camera:
                return True
    return False


def look_through(context, scene):
    """A 3D View that looks through the game camera: one that shows a camera already, else the one the button is in."""
    context = context or bpy.context
    screen = getattr(context, "screen", None)
    if screen is None:
        return None
    camera = state.get(scene).camera
    views = [a for a in screen.areas if a.type == "VIEW_3D"]
    shows_camera = [a for a in views if a.spaces.active.region_3d is not None
                    and a.spaces.active.region_3d.view_perspective == "CAMERA"]
    if any(_view_camera(a.spaces.active, scene) == camera for a in shows_camera):
        return None
    area = getattr(context, "area", None)
    area = shows_camera[0] if shows_camera else (area if area in views else (views[0] if views else None))
    if area is None:
        return None
    space = area.spaces.active
    if space.use_local_camera:
        space.camera = camera
    if space.region_3d is not None:
        space.region_3d.view_perspective = "CAMERA"
    area.tag_redraw()
    return area


# ---------------------------------------------------------------------------------------------------------------------
# The camera's own movement
# ---------------------------------------------------------------------------------------------------------------------
def select_camera(scene, context):
    """Selects the camera to move it; a click with the camera selected goes back to the rig (or the weapon control)."""
    st = state.get(scene)
    if not _alive(scene, st.camera):
        _ensure_objects(scene)
        apply(scene)
    if context.mode != "OBJECT" and context.active_object is not None:
        bpy.ops.object.mode_set(mode="OBJECT")
    layer = context.view_layer
    camera = st.camera
    back = camera_selected(scene, context)
    target = next((o for o in (st.rig, st.control) if _alive(scene, o)), None) if back else camera
    for other in list(context.selected_objects):
        other.select_set(False, view_layer=layer)
    if target is None:
        layer.objects.active = None
        return False
    if target.hide_get(view_layer=layer):
        target.hide_set(False, view_layer=layer)
    target.select_set(True, view_layer=layer)
    layer.objects.active = target
    return target == camera


def camera_selected(scene, context):
    camera = state.get(scene).camera
    layer = context.view_layer
    return _alive(scene, camera) and layer.objects.active == camera and camera.select_get(view_layer=layer)


def camera_moved(scene):
    """The user moved TA_Camera itself away from the view."""
    camera = state.get(scene).camera
    return camera is not None and not _close(camera.matrix_basis, Matrix.Identity(4), 1.0e-5, 1.0e-5)


def camera_keyed(scene):
    """The action that plays has keys for TA_Camera."""
    camera = state.get(scene).camera
    data = camera.animation_data if camera is not None else None
    action, slot = (data.action, getattr(data, "action_slot", None)) if data is not None else (None, None)
    if action is None or slot is None:
        return False
    for layer in action.layers:
        for strip in layer.strips:
            bag = strip.channelbag(slot) if hasattr(strip, "channelbag") else None
            if bag is not None and len(bag.fcurves):
                return True
    return False


def keep_camera(scene):
    """The camera's place becomes the view (the hip view, or the aimed view when aimed in); the camera sits on it again
    with no move of its own."""
    st = state.get(scene)
    camera = st.camera
    if camera is None or not is_on(scene):
        return False, "Switch the game view on first."
    if camera_keyed(scene):
        return False, "The camera has keys in this action: they are its movement. Delete them to use its place as the view."
    if 0.0 < st.aim < 1.0:
        return False, "Click Hip or Aimed In first: this sets one of the two."
    layer = common.view_layer_of(scene)
    layer.update()
    world = _rigid(camera.matrix_world)
    local = _space_world(scene).inverted() @ world
    weapon = state.find_weapon(st, st.active_uid)[1]
    if st.aim <= 0.0:
        if weapon is not None:
            local = local @ _offset(weapon.hip_distance, weapon.hip_height, weapon.hip_side).inverted()
        st.hip_matrix = _flat(local)
        st.hip_from = "your camera"
        what = "hip view"
    else:
        aim = find_aim(weapon, st.sight_in_use)
        if aim is None:
            return False, "There is no weapon to aim."
        aim.matrix = _flat(local @ _offset(aim.distance, aim.height, aim.side).inverted())
        aim.held = True
        what = "aimed view for the {}".format(aim.name)
    camera.matrix_basis = Matrix.Identity(4)
    apply(scene)
    return True, "The camera's place is the {} now.".format(what)


def reset_hip(scene):
    st = state.get(scene)
    weapon = state.find_weapon(st, st.active_uid)[1]
    if weapon is not None:
        for name in ("hip_distance", "hip_height", "hip_side"):
            _set(weapon, name, 0.0)
    st.hip_set = False
    if st.camera is not None and not camera_keyed(scene):
        st.camera.matrix_basis = Matrix.Identity(4)
    apply(scene)


def reset_aim(scene):
    st = state.get(scene)
    weapon = state.find_weapon(st, st.active_uid)[1]
    aim = find_aim(weapon, st.sight_in_use)
    if aim is not None:
        weapon.aims.remove(next(i for i, a in enumerate(weapon.aims) if a.sight == st.sight_in_use))
    if st.camera is not None and not camera_keyed(scene):
        st.camera.matrix_basis = Matrix.Identity(4)
    apply(scene)


# ---------------------------------------------------------------------------------------------------------------------
# Noticing a scope that was moved, switched or selected
# ---------------------------------------------------------------------------------------------------------------------
def _watch_key(scene):
    st = state.get(scene)
    weapon = state.find_weapon(st, st.active_uid)[1]
    if weapon is None:
        return None
    scopes = tuple((o.name, tuple(round(v, 5) for row in o.matrix_basis for v in row))
                   for o in sights.mounted_scopes(scene, weapon))
    active = armory._active_object(scene)
    picked = active.name if active is not None and any(active.name == s[0] for s in scopes) else ""
    return st.active_uid, st.rig.name if st.rig is not None else "", picked, scopes


_BUSY = ("TRANSFORM_OT", "ANIM_OT", "SCREEN_OT", "VIEW3D_OT", "POSE_OT", "ARMATURE_OT", "OBJECT_OT", "ACTION_OT",
         "GRAPH_OT", "NLA_OT", "MARKER_OT", "UI_OT", "GIZMOGROUP_OT", "WM_OT")


def _user_is_busy():
    """The user drags, plays, scrubs or navigates: the camera is left alone until they are done."""
    wm = getattr(bpy.context, "window_manager", None)
    if wm is None:
        return True
    for window in wm.windows:
        for op in getattr(window, "modal_operators", ()):
            if op.bl_idname.startswith(_BUSY):
                return True
    return False


def _timer():
    try:
        scene = bpy.context.scene
        if scene is not None and hasattr(scene, "triaxis_armory") and is_on(scene) and not _user_is_busy():
            if not _alive(scene, scene.triaxis_armory.camera):
                disable(scene)          # the user deleted the camera: that is Game View off, with their own camera back
                common.tag_redraw_all()
            elif _WATCH.get(scene.name) != _watch_key(scene):
                refresh(scene)
    except Exception as error:  # noqa: BLE001
        common.log("game view: {}".format(error))
    return TIMER_SECONDS


@persistent
def on_load_post(*_args):
    _WATCH.clear()
    _INFO.clear()


# ---------------------------------------------------------------------------------------------------------------------
# The red dot and the scope picture
# ---------------------------------------------------------------------------------------------------------------------
def frame_center_world(camera, scene):
    """The middle of the camera's picture as a world point 1 m in front of it."""
    corners = camera.data.view_frame(scene=scene)
    center = sum(corners, Vector((0.0, 0.0, 0.0))) / 4.0
    if abs(center.z) > 1.0e-9:
        center = center / abs(center.z)
    return camera.matrix_world @ center


def _disc(cx, cy, radius, segments=28):
    points = [(cx + radius * math.cos(2.0 * math.pi * i / segments),
               cy + radius * math.sin(2.0 * math.pi * i / segments)) for i in range(segments)]
    return [(cx, cy)] + points, [(0, 1 + i, 1 + (i + 1) % segments) for i in range(segments)]


def _fill(shader, verts, tris, color):
    from gpu_extras.batch import batch_for_shader  # type: ignore
    batch = batch_for_shader(shader, "TRIS", {"pos": verts}, indices=tris)
    shader.bind()
    shader.uniform_float("color", color)
    batch.draw(shader)


def scope_picture(x0, y0, width, height, alpha, segments=96):
    """The black round a scope's round picture and its cross: [(verts, tris, color)] in region pixels."""
    cx, cy, radius = x0 + width * 0.5, y0 + height * 0.5, height * 0.47
    rim, tris = [], []
    half_w, half_h = width * 0.5, height * 0.5
    for i in range(segments):
        a = 2.0 * math.pi * i / segments
        c, s = math.cos(a), math.sin(a)
        reach = min(half_w / abs(c) if abs(c) > 1e-6 else 1e9, half_h / abs(s) if abs(s) > 1e-6 else 1e9)
        rim.append((cx + c * radius, cy + s * radius))
        rim.append((cx + c * reach, cy + s * reach))
    for i in range(segments):
        a, b = 2 * i, 2 * ((i + 1) % segments)
        tris += [(a, a + 1, b + 1), (a, b + 1, b)]
    corners = []
    for sx, sy in ((1, 1), (-1, 1), (-1, -1), (1, -1)):       # the frame's corners, between two spokes
        angle = math.atan2(sy * half_h, sx * half_w) % (2.0 * math.pi)
        i = int(angle / (2.0 * math.pi) * segments) % segments
        k = len(rim) + len(corners)
        corners.append((cx + sx * half_w, cy + sy * half_h))
        tris.append((2 * i + 1, k, 2 * ((i + 1) % segments) + 1))
    layers = [(rim + corners, tris, (0.0, 0.0, 0.0, alpha))]
    thin, gap = max(1.0, height * 0.0012), height * 0.012
    for (ax, ay, bx, by) in ((cx - radius, cy - thin, cx - gap, cy + thin), (cx + gap, cy - thin, cx + radius, cy + thin),
                             (cx - thin, cy - radius, cx + thin, cy - gap), (cx - thin, cy + gap, cx + thin, cy + radius)):
        layers.append(([(ax, ay), (bx, ay), (bx, by), (ax, by)], [(0, 1, 2), (0, 2, 3)], (0.0, 0.0, 0.0, alpha)))
    return layers


def _frame_in_region(region, rv3d, camera, scene):
    from bpy_extras.view3d_utils import location_3d_to_region_2d  # type: ignore
    points = [location_3d_to_region_2d(region, rv3d, camera.matrix_world @ c) for c in camera.data.view_frame(scene=scene)]
    if any(p is None for p in points):
        return None
    x0, x1 = min(p.x for p in points), max(p.x for p in points)
    y0, y1 = min(p.y for p in points), max(p.y for p in points)
    return (x0, y0, x1 - x0, y1 - y0) if x1 - x0 > 8.0 and y1 - y0 > 8.0 else None


def scope_amount(scene):
    """How much of the scope picture shows (0 .. 1): with Scope Picture on, over the last fifth of aiming in through a
    tube scope."""
    st = state.get(scene)
    if not st.scope_picture or not is_on(scene) or not _INFO.get(scene.name, {}).get("tube"):
        return 0.0
    return max(0.0, min(1.0, (st.aim - 0.8) / 0.2))


def _draw():
    """In a 3D View that looks through the game camera: the red dot in the middle of its picture. Also with the view's
    overlays switched off (a clean view is where the dot is wanted most): the checkbox alone decides."""
    try:
        context = bpy.context
        scene, space, region, rv3d = context.scene, context.space_data, context.region, context.region_data
        if scene is None or space is None or rv3d is None or rv3d.view_perspective != "CAMERA" \
                or not hasattr(scene, "triaxis_armory"):
            return
        st = scene.triaxis_armory
        camera = _view_camera(space, scene)
        if camera is None or camera.type != "CAMERA" or camera != st.camera:
            return
        import gpu  # type: ignore
        from bpy_extras.view3d_utils import location_3d_to_region_2d  # type: ignore
        shader = gpu.shader.from_builtin("UNIFORM_COLOR")
        amount = scope_amount(scene)
        if amount > 0.0:
            frame = _frame_in_region(region, rv3d, camera, scene)
            if frame is not None:
                gpu.state.blend_set("ALPHA")
                for verts, tris, color in scope_picture(*frame, amount):
                    _fill(shader, verts, tris, color)
                gpu.state.blend_set("NONE")
        if not st.show_dot:
            return
        point = location_3d_to_region_2d(region, rv3d, frame_center_world(camera, scene))
        if point is None:
            return
        scale = context.preferences.system.ui_scale
        gpu.state.blend_set("ALPHA")
        for radius, color in ((DOT_RADIUS * scale + max(1.0, scale), DOT_EDGE_RGBA), (DOT_RADIUS * scale, DOT_RGBA)):
            _fill(shader, *_disc(point.x, point.y, radius), color)
        gpu.state.blend_set("NONE")
    except Exception as error:  # noqa: BLE001  (a draw handler that raises would spam every redraw)
        if _DRAW["error"] != str(error):
            _DRAW["error"] = str(error)
            common.log("could not draw the center dot: {}".format(error))


def info(scene):
    return _INFO.get(scene.name, {})


def register():
    if not bpy.app.background and _DRAW["handle"] is None:
        _DRAW["handle"] = bpy.types.SpaceView3D.draw_handler_add(_draw, (), "WINDOW", "POST_PIXEL")
    if on_load_post not in bpy.app.handlers.load_post:
        bpy.app.handlers.load_post.append(on_load_post)
    if not bpy.app.timers.is_registered(_timer):
        bpy.app.timers.register(_timer, first_interval=TIMER_SECONDS, persistent=True)


def unregister():
    if _DRAW["handle"] is not None:
        bpy.types.SpaceView3D.draw_handler_remove(_DRAW["handle"], "WINDOW")
        _DRAW["handle"] = None
    while on_load_post in bpy.app.handlers.load_post:
        bpy.app.handlers.load_post.remove(on_load_post)
    if bpy.app.timers.is_registered(_timer):
        bpy.app.timers.unregister(_timer)
