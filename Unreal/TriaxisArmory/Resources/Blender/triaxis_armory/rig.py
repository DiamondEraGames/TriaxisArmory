# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Assign Rig: the weapons go into a character's hand (Auto-Rig Pro, Rigify, Unreal Mannequin, Mixamo or any
armature with hand bones), without changing the rig itself.

The weapon control's bone gets three Child Of constraints (right hand, left hand, the rig's root); one is on at a time
(Weapon Follows: Right Hand / Left Hand / Free). Switching keeps the weapon exactly where it is on the current frame:
the newly followed bone's constraint takes an inverse matrix that cancels the jump, so nothing is keyed. A rig without
a root bone (Mixamo, the Mannequin from FBX, game-engine exports) follows its armature object in Free mode.
Put Weapon in Hand moves the control so the shown weapon's grip sits in the followed hand's palm, barrel along the
character's front. The front comes from the rest skeleton (up from the arms' root to the shoulders, forward =
up x (right - left)), so FBX imports with a 90 degree X rotation and characters facing +Y are right too.
The constraints never take the hand's scale: an importer's 0.01 object scale, or applying it later, keeps the weapon's
size.
"""

import math
import re

import bpy  # type: ignore
from mathutils import Matrix, Vector  # type: ignore

from . import armory, common, layout, state

UPDATING = False

# Bone name candidates per rig kind: (right hand, left hand, root). Root: a root or trajectory bone at the character's
# feet; none (an empty name) means Free follows the armature object. ARP's root.x and Rigify's metarig spine are hips.
_ARP = (("hand.r",), ("hand.l",), ("c_traj", "c_pos"))
_RIGIFY = (("DEF-hand.R", "ORG-hand.R", "hand_fk.R"), ("DEF-hand.L", "ORG-hand.L", "hand_fk.L"), ("root",))
_UE = (("hand_r",), ("hand_l",), ("root",))
_METARIG = (("hand.R",), ("hand.L",), ())
_MIXAMO_RE = re.compile(r"^(mixamorig\d*:)?RightHand$")
# Top bones that move the whole character, by name (case ignored).
_ROOT_NAMES = ("root", "master", "c_traj", "c_pos", "world", "global", "main", "god", "origin", "ground", "base")
# Top bones that are the hips, not a root: Free must not follow them.
_HIPS_WORDS = ("hip", "hips", "pelvis", "spine", "cog", "com", "torso")
_HIPS_NAMES = ("root.x",)   # Auto-Rig Pro's hips (its game-engine exports keep the name)

RIG_LABELS = {
    "ARP": "Auto-Rig Pro",
    "RIGIFY": "Rigify",
    "RIGIFY_METARIG": "Rigify metarig (not generated)",
    "UE": "Unreal Mannequin",
    "MIXAMO": "Mixamo",
    "GENERIC": "Other armature",
}

_SIDE_TOKENS = {"R": ("r", "right", "rt"), "L": ("l", "left", "lf", "lt")}
_NOT_A_HAND = ("thumb", "index", "middle", "mid", "ring", "pinky", "little", "finger", "metacarpal", "carpal", "twist",
               "roll", "ik", "fk", "pole", "target", "mch", "tweak", "ctrl", "ctl", "control", "helper", "end", "nub",
               "tip", "ref", "socket", "attach", "prop", "weapon", "gun", "scale", "rot", "parent", "vis", "mstr",
               "drv", "pivot", "tgt", "handle")
_HELPER_BONES = ("twist", "roll", "ik", "fk", "pole", "target", "mch", "tweak", "ctrl", "ctl", "control", "helper",
                 "ref", "socket", "attach", "prop", "weapon", "gun", "scale", "rot", "parent", "vis")
_KNUCKLE = re.compile(r"(index|middle|ring|pinky|little)[^a-z0-9]*0?1(?![0-9])")


def _first(names, bones):
    for name in names:
        if name in bones:
            return name
    return ""


def _tokens(name):
    """mixamorig1:RightHand -> [mixamorig1, right, hand]; r_hand, rHand, RHand, Bip001 R Hand -> [.., r, hand]."""
    text = re.sub(r"([a-z0-9])([A-Z])", r"\1 \2", name)
    text = re.sub(r"([A-Z])([A-Z][a-z])", r"\1 \2", text)
    return [t for t in re.split(r"[^a-z0-9]+", text.lower()) if t]


def _guess(bones, side):
    """Any armature: the hand bone of one side by its name (a 'hand' word and a side word, whatever the separators or
    the order: hand_r, hand.R, r_hand, rHand, RightHand, Bip001 R Hand, CC_Base_R_Hand, J_Bip_R_Hand...). Fingers, twist,
    IK/FK controls and end bones are left out. The hand the mesh follows wins: deform bones first, then DEF- names,
    then the shortest; equal ones by name, so the choice never depends on the order Blender lists the bones in."""
    best, best_key = "", None
    for bone in bones:
        tokens = _tokens(bone.name)
        if "hand" not in tokens or not any(t in _SIDE_TOKENS[side] for t in tokens):
            continue
        if any(t.startswith(_NOT_A_HAND) for t in tokens if t != "hand" and t not in _SIDE_TOKENS[side]):
            continue
        key = (0 if bone.use_deform else 1, 0 if "def" in tokens else 1, len(tokens), len(bone.name), bone.name)
        if best_key is None or key < best_key:
            best, best_key = bone.name, key
    return best


def _guess_root(bones):
    """The bone that moves the whole character: a bone named like one (root, master, c_traj...), else the top bone with
    the most bones under it unless that is the hips; '' (the armature object) when there is none. Never a
    free-floating helper such as an eye target."""
    tops = [b for b in bones if b.parent is None]
    by_name = {b.name.lower(): b.name for b in tops}
    for wanted in _ROOT_NAMES:
        if wanted in by_name:
            return by_name[wanted]
    if not tops:
        return ""
    top = max(tops, key=lambda b: (len(b.children_recursive), b.name))
    if len(top.children_recursive) < 2 or top.name in _HIPS_NAMES \
            or any(t.startswith(_HIPS_WORDS) for t in _tokens(top.name)):
        return ""
    return top.name


def _mixamo_prefix(names):
    """'mixamorig:', 'mixamorig1:'... or '' (Mixamo names without a prefix), else None."""
    for name in names:
        match = _MIXAMO_RE.match(name)
        if match:
            prefix = match.group(1) or ""
            if {prefix + "LeftHand", prefix + "RightForeArm", prefix + "RightUpLeg"} <= names:
                return prefix
    return None


def _has_rigify_types(rig_obj):
    for pose_bone in rig_obj.pose.bones:
        value = getattr(pose_bone, "rigify_type", None)
        if value is None:
            try:
                value = pose_bone.get("rigify_type")
            except (TypeError, AttributeError):
                value = None
        if value:
            return True
    return False


def detect(rig_obj):
    """(kind, right hand, left hand, root) for an armature object. Root '' = the armature object."""
    bones = rig_obj.data.bones
    names = set(b.name for b in bones)
    data_keys = set(rig_obj.data.keys())
    prefix = None
    if "arp_rig_type" in data_keys or "arp_rig_type" in rig_obj.keys() or ("c_traj" in names and "c_pos" in names):
        kind, table = "ARP", _ARP
    elif any(n.startswith("DEF-") for n in names) and ("rig_id" in data_keys or (
            any(n.startswith("ORG-") for n in names) and any(n.startswith("MCH-") for n in names))):
        kind, table = "RIGIFY", _RIGIFY
    elif _mixamo_prefix(names) is not None:
        prefix = _mixamo_prefix(names)
        kind, table = "MIXAMO", ((prefix + "RightHand",), (prefix + "LeftHand",), ())
    elif "hand_r" in names and "hand_l" in names:
        kind, table = "UE", _UE
    elif "hand.R" in names and "forearm.R" in names and not any(n.startswith(("DEF-", "ORG-", "MCH-")) for n in names):
        # Rigify's metarig names. Only a real metarig (bones with Rigify types) can be generated; an imported skeleton
        # with these names is just an armature.
        kind, table = ("RIGIFY_METARIG" if _has_rigify_types(rig_obj) else "GENERIC"), _METARIG
    else:
        kind, table = "GENERIC", ((), (), ())
    right = _first(table[0], names) or _guess(bones, "R")
    left = _first(table[1], names) or _guess(bones, "L")
    root = _first(table[2], names) or _guess_root(bones)
    return kind, right, left, root


def _bone_world(rig_obj, bone_name):
    if not bone_name:
        return rig_obj.matrix_world.copy()   # no root bone: the armature object
    pose_bone = rig_obj.pose.bones.get(bone_name)
    if pose_bone is None:
        return None
    return rig_obj.matrix_world @ pose_bone.matrix


def _rigid(matrix):
    """matrix without its scale: what the follow constraints use (they do not take the hand's scale, so an importer's
    0.01 object scale, or applying it later with Ctrl+A, never changes the weapon's size)."""
    loc, rot, _scale = matrix.decompose()
    return Matrix.LocRotScale(loc, rot, Vector((1.0, 1.0, 1.0)))


def _setup_constraint(con, rig_obj, subtarget, influence):
    con.target = rig_obj
    con.subtarget = subtarget
    con.influence = influence
    con.use_scale_x = con.use_scale_y = con.use_scale_z = False


def _evaluate(scene):
    layer = common.view_layer_of(scene)
    layer.update()


def _control_bone(control):
    return control.pose.bones[common.CONTROL_BONE]


def _constraint(control, mode):
    pose_bone = _control_bone(control)
    name = common.FOLLOW_CONSTRAINTS[mode]
    con = pose_bone.constraints.get(name)
    if con is None:
        con = pose_bone.constraints.new("CHILD_OF")
        con.name = name
        con.influence = 0.0
    return con


def _unconstrained_world(control):
    """The control bone's place from its own transform only (rest x pose values), in world space."""
    pose_bone = _control_bone(control)
    return control.matrix_world @ pose_bone.bone.matrix_local @ pose_bone.matrix_basis


def _bone_for_mode(st, mode):
    return {"RIGHT": st.hand_r, "LEFT": st.hand_l, "FREE": st.root_bone}[mode]


def _bone_missing(rig_obj, bone, mode):
    """True when mode's bone cannot be followed (Free with no root bone follows the armature object)."""
    if not bone:
        return mode != "FREE"
    return rig_obj.pose.bones.get(bone) is None


def set_follow(scene, mode, keep_in_place=True):
    """Makes the control follow `mode`'s bone, keeping the weapon where it is now (nothing is keyed)."""
    global UPDATING
    st = state.get(scene)
    control = st.control
    rig_obj = st.rig
    if control is None or rig_obj is None:
        return False, "Assign a rig first."
    bone = _bone_for_mode(st, mode)
    if _bone_missing(rig_obj, bone, mode):
        return False, "The rig has no bone '{}': pick the {} bone in the Rig panel.".format(
            bone, {"RIGHT": "right hand", "LEFT": "left hand", "FREE": "root"}[mode])
    _evaluate(scene)
    current = control.matrix_world @ _control_bone(control).matrix   # where the weapon is now, all constraints applied
    for other in common.FOLLOW_CONSTRAINTS:
        _setup_constraint(_constraint(control, other), rig_obj, _bone_for_mode(st, other) or "",
                          1.0 if other == mode else 0.0)
    if keep_in_place:
        con = _constraint(control, mode)
        target = _rigid(_bone_world(rig_obj, bone))
        # Child Of: world = target @ inverse @ own. Solve the inverse that keeps `current`.
        con.inverse_matrix = target.inverted() @ current @ _unconstrained_world(control).inverted()
    UPDATING = True
    try:
        if st.follow != mode:
            st.follow = mode
    finally:
        UPDATING = False
    _evaluate(scene)
    return True, "The weapon now follows {}.".format({"RIGHT": "the right hand", "LEFT": "the left hand",
                                                       "FREE": "the character's root only"}[mode])


def actual_follow(st):
    """The mode whose constraint is on (what the weapon really follows), or None."""
    control = st.control
    if control is None or control.pose is None or control.pose.bones.get(common.CONTROL_BONE) is None:
        return None
    constraints = control.pose.bones[common.CONTROL_BONE].constraints
    for mode, name in common.FOLLOW_CONSTRAINTS.items():
        con = constraints.get(name)
        if con is not None and con.influence > 0.5:
            return mode
    return None


def show_actual_follow(scene):
    """Puts Weapon Follows back on the mode the weapon really follows (after a switch that could not be made)."""
    global UPDATING
    st = state.get(scene)
    mode = actual_follow(st)
    if mode is not None and st.follow != mode:
        UPDATING = True
        try:
            st.follow = mode
        finally:
            UPDATING = False


def missing_bones(st):
    """Labels of the hand bones the Rig panel still has to pick ('left hand', ...)."""
    if st.rig is None:
        return []
    bones = st.rig.data.bones
    return [label for name, label in ((st.hand_r, "right hand"), (st.hand_l, "left hand"))
            if not name or bones.get(name) is None]


def tell(message):
    """A short popup in a Blender with a window (update callbacks cannot report)."""
    if bpy.app.background:
        return
    wm = getattr(bpy.context, "window_manager", None)
    if wm is None:
        return

    def draw(menu, _context):
        menu.layout.label(text=message)
    try:
        wm.popup_menu(draw, title="TriaxisArmory", icon="ERROR")
    except (RuntimeError, AttributeError):
        pass


def retarget_constraints(scene):
    """After a hand or root bone name changed in the panel: point the constraints at it, the weapon staying put."""
    st = state.get(scene)
    if st.rig is None or st.control is None:
        return
    placed = any(c.name in common.FOLLOW_CONSTRAINTS.values() for c in _control_bone(st.control).constraints)
    if not placed and st.follow in ("RIGHT", "LEFT") and _bone_for_mode(st, st.follow):
        put_in_hand(scene)   # the hand was picked by hand after Assign Rig found none: put the weapon in it now
        return
    ok, message = set_follow(scene, st.follow)
    if not ok:
        common.log(message)


def _arm_chain(rig_obj, hand):
    """Rest heads (armature space) of the hand, the forearm and the upper arm."""
    points = []
    bone = rig_obj.data.bones.get(hand)
    while bone is not None and len(points) < 3:
        points.append(bone.head_local.copy())
        bone = bone.parent
    return points


def _snap_axis(vector, max_angle=0.45):
    """vector turned onto the armature's nearest axis when within max_angle radians (about 25 degrees), else as is."""
    if vector.length < 1e-9:
        return None
    unit = vector.normalized()
    index = max(range(3), key=lambda i: abs(unit[i]))
    if abs(unit[index]) >= math.cos(max_angle):
        axis = Vector((0.0, 0.0, 0.0))
        axis[index] = 1.0 if unit[index] > 0 else -1.0
        return axis
    return unit


def _fallback_frame(rig_obj):
    """(forward, up) without both hands: up is the rig's own axis that points most upward in the scene (+Z for rigs made
    in Blender, +Y for Y-up FBX imports whose object carries a 90 degree turn about X), forward the rig's front for it."""
    rot = rig_obj.matrix_world.to_3x3().normalized()
    axes = [Vector(a) for a in ((1, 0, 0), (-1, 0, 0), (0, 1, 0), (0, -1, 0), (0, 0, 1), (0, 0, -1))]
    up_local = max(axes, key=lambda a: (rot @ a).z)
    turn = Vector((0.0, 0.0, 1.0)).rotation_difference(up_local)
    return (rot @ (turn @ Vector((0.0, -1.0, 0.0)))).normalized(), (rot @ up_local).normalized()


def character_frame(rig_obj, hand_r, hand_l):
    """The character's (forward, up) in world space, from its rest skeleton: up from the root of the arm chain to the
    shoulders, forward = up x (right side - left side)."""
    rot = rig_obj.matrix_world.to_3x3()
    bones = rig_obj.data.bones
    if not hand_r or not hand_l or bones.get(hand_r) is None or bones.get(hand_l) is None:
        return _fallback_frame(rig_obj)
    right = _arm_chain(rig_obj, hand_r)
    left = _arm_chain(rig_obj, hand_l)
    top = bones[hand_r]
    while top.parent is not None:
        top = top.parent
    # In the armature's own space: up from the root of the arm chain to the shoulders, side = right - left.
    side = sum(right, Vector()) / len(right) - sum(left, Vector()) / len(left)
    up = _snap_axis((right[-1] + left[-1]) * 0.5 - top.head_local)
    if side.length < 1e-9 or up is None:
        return _fallback_frame(rig_obj)
    side -= up * side.dot(up)
    if side.length < 1e-9:
        return _fallback_frame(rig_obj)
    forward = _snap_axis(up.cross(side.normalized())) or up.cross(side.normalized())
    # A rest pose leans a little (spine, A-pose arms): the armature's nearest axes keep the weapon level.
    return (rot @ forward).normalized(), (rot @ up).normalized()


def _knuckles(bone, forearm):
    """Rest heads of the first finger joints (index, middle, ring, pinky; not the thumb) under a hand bone: by the
    fingers' names first (index1, index_01, f_index.01, RightHandIndex1...: deform bones anywhere under the hand, past
    ARP's base bones and UE's metacarpals), else the hand's own children that are not helpers."""
    wrist = bone.head_local
    reach = 0.6 * forearm   # farther than that is no knuckle (an end bone, a prop)
    points = []
    for child in bone.children_recursive:
        low = child.name.lower().split(":")[-1].replace("righthand", "").replace("lefthand", "")
        if not child.use_deform or any(k in low for k in ("base", "meta", "palm", "carpal", "offset")):
            continue
        if _KNUCKLE.search(low) and (child.head_local - wrist).length <= reach:
            points.append(child.head_local)
    if points:
        return points
    for child in bone.children:
        tokens = _tokens(child.name)
        if any(t.startswith(("thumb", "pollex")) for t in tokens) or "finger0" in tokens:
            continue
        if any(t.startswith(_HELPER_BONES) for t in tokens):   # twist, IK/FK, gun, prop... bones
            continue
        joint = child
        if (any(t.startswith(("metacarpal", "carpal", "palm")) for t in tokens)
                or (child.head_local - wrist).length < 0.15 * forearm) and child.children:
            joint = child.children[0]
        if (joint.head_local - wrist).length <= reach:
            points.append(joint.head_local)
    return points


def _is_forearm(tokens):
    return (any(t.startswith(("forearm", "lowerarm", "ulna", "radius", "elbow")) for t in tokens)
            or ("arm" in tokens and ("fore" in tokens or "lower" in tokens)))


def _forearm(bone):
    """Elbow to wrist in rest space when the hand hangs under a forearm, else None. A forearm split in segments
    (Rigify's DEF-forearm.R and DEF-forearm.R.001, twist chains) counts whole; an unnamed parent counts when it is
    named like an arm or ends at the wrist."""
    wrist = bone.head_local
    top = None
    parent = bone.parent
    while parent is not None and _is_forearm(_tokens(parent.name)):
        top = parent
        parent = parent.parent
    if top is None and bone.parent is not None:
        p = bone.parent
        if any(t.startswith("arm") for t in _tokens(p.name)) or \
                (p.tail_local - wrist).length <= 0.25 * max(p.length, 1e-6):
            top = p
    if top is None:
        return None
    vector = wrist - top.head_local
    return vector if vector.length > 1e-9 else None


def palm_point(rig_obj, hand):
    """The palm centre in the armature's rest space: halfway from the wrist to the knuckles (the first joints of the
    fingers) when the hand has fingers; hand bones do not end at the knuckles on every rig (Auto-Rig Pro's ends near
    the wrist, FBX and glTF importers set the tail anywhere). A hand without fingers: the hand bone's middle when the
    bone runs along the arm with a hand's length, else 0.18 forearm along the arm."""
    bone = rig_obj.data.bones[hand]
    wrist, tail = bone.head_local, bone.tail_local
    along_arm = _forearm(bone)   # elbow to wrist, when the hand hangs under a forearm
    forearm = along_arm.length if along_arm is not None else max(bone.length * 2.5, 1e-6)
    knuckles = _knuckles(bone, forearm)
    if knuckles:
        mean = sum(knuckles, Vector()) / len(knuckles)
        if (mean - wrist).length > 0.05 * forearm:
            return wrist + (mean - wrist) * 0.5
    if along_arm is None:
        return (wrist + tail) * 0.5   # nothing to measure a hand by: the hand bone's middle
    hand_vec = tail - wrist
    if hand_vec.length > 1e-9 and 0.12 <= hand_vec.length / forearm <= 0.65 and (
            along_arm is None or along_arm.length < 1e-9 or hand_vec.normalized().dot(along_arm.normalized()) > 0.8):
        return (wrist + tail) * 0.5
    direction = hand_vec
    if direction.length < 1e-9 or (along_arm is not None and along_arm.length > 1e-9
                                   and direction.normalized().dot(along_arm.normalized()) < 0.5):
        direction = along_arm
    if direction is None or direction.length < 1e-9:
        return wrist.copy()
    return wrist + direction.normalized() * (0.18 * forearm)


def _active_weapon(st):
    return state.find_weapon(st, st.active_uid)[1] or (st.weapons[0] if len(st.weapons) else None)


def _has_grip_socket(scene, weapon):
    """The weapon came with a right-hand grip socket (Grip, grip_r, hand_r...: what the importer takes as the grip)."""
    from . import importer
    for obj in armory.armory_objects(scene):
        if obj.get(common.P_ROLE) == "socket" and obj.get(common.P_WEAPON) == weapon.uid and \
                str(obj.get("ta_socket", "")).lower() in importer._GRIP_SOCKETS:
            return True
    return False


def put_in_hand(scene):
    """Moves the weapon control so the shown weapon's grip is in the followed hand, its barrel along the character's
    front and its top up. Keyed weapon-control channels in the current action win over this (key it to keep it)."""
    st = state.get(scene)
    rig_obj = st.rig
    if rig_obj is None:
        return False, "Assign a rig first."
    control = armory.ensure_control(scene)   # (made again, the weapons hanging on it, if it was deleted)
    mode = st.follow if st.follow in ("RIGHT", "LEFT") else "RIGHT"
    hand = _bone_for_mode(st, mode)
    if not hand or rig_obj.pose.bones.get(hand) is None:
        return False, "The rig has no {} bone '{}': pick it in the Rig panel.".format(
            "right-hand" if mode == "RIGHT" else "left-hand", hand)
    weapon = _active_weapon(st)
    forward = Vector(weapon.forward) if weapon is not None else Vector((0.0, -1.0, 0.0))
    up = Vector(weapon.up) if weapon is not None else Vector((0.0, 0.0, 1.0))
    grip = Vector(weapon.grip) if weapon is not None else Vector((0.0, 0.0, 0.0))
    _evaluate(scene)
    char_forward, char_up = character_frame(rig_obj, st.hand_r, st.hand_l)
    rotation = layout.align_matrix(forward, up, char_forward, char_up)
    hand_world = _rigid(_bone_world(rig_obj, hand))
    # The palm, carried from the rest skeleton by the posed hand.
    pose_bone = rig_obj.pose.bones[hand]
    offset = pose_bone.bone.matrix_local.inverted() @ palm_point(rig_obj, hand)
    position = rig_obj.matrix_world @ pose_bone.matrix @ offset
    # The control bone rests at the origin with identity axes: its world matrix is the weapons' world matrix.
    wanted = Matrix.Translation(position - (rotation.to_3x3() @ grip)) @ rotation
    control_bone = _control_bone(control)
    control_bone.matrix_basis = Matrix.Identity(4)
    for other in common.FOLLOW_CONSTRAINTS:
        _setup_constraint(_constraint(control, other), rig_obj, _bone_for_mode(st, other) or "",
                          1.0 if other == mode else 0.0)
    con = _constraint(control, mode)
    con.inverse_matrix = hand_world.inverted() @ wanted @ _unconstrained_world(control).inverted()
    global UPDATING
    UPDATING = True
    try:
        st.follow = mode
    finally:
        UPDATING = False
    _evaluate(scene)
    _view_changed(scene)
    note = ""
    if weapon is not None and not _has_grip_socket(scene, weapon):
        note += (" {} has no Grip socket, so its origin is in the palm: add a socket named Grip at the pistol grip "
                 "and export it again to hold it there.").format(weapon.name)
    if _control_keyed(control):
        note += " The weapon control has keys in this action: they move it again (press I on it to key the new place)."
    return True, "Put {} in the {} hand.{}".format(weapon.name if weapon else "the weapon",
                                                  "right" if mode == "RIGHT" else "left", note)


def _view_changed(scene):
    """The weapon sits differently in the hand: the game view aims along its sights again."""
    from . import view
    view.forget_aims(scene)
    view.refresh(scene)


def _control_keyed(control):
    data = control.animation_data
    action = data.action if data is not None else None
    if action is None:
        return False
    if hasattr(action, "layers"):
        # Slotted actions (4.4+): the control's own slot. (4.4's legacy action.fcurves is the FIRST slot's only.)
        curves = []
        slot = getattr(data, "action_slot", None)
        for layer in action.layers:
            for strip in layer.strips:
                bag = strip.channelbag(slot) if slot is not None and hasattr(strip, "channelbag") else None
                if bag is not None:
                    curves.extend(bag.fcurves)
    else:
        curves = list(action.fcurves)
    return any(common.CONTROL_BONE in c.data_path for c in curves)


def assign(scene, rig_obj):
    """Assign Rig: the weapons go into rig_obj's right hand and its action becomes the shown weapon's action."""
    st = state.get(scene)
    if rig_obj is None or rig_obj.type != "ARMATURE":
        return False, "Select your character's armature first (click it in the viewport or the Outliner)."
    if rig_obj.get(common.P_ROLE) is not None:
        return False, "That is one of TriaxisArmory's own armatures: select your character's rig."
    if rig_obj.library is not None:
        return False, ("{} is linked from {} and cannot be animated in this file. Make it editable first (select it, "
                       "Object > Library Override > Make > Selected & Content), then assign the override.").format(
            rig_obj.name, bpy.path.basename(rig_obj.library.filepath))
    if rig_obj.animation_data is not None and getattr(rig_obj.animation_data, "use_tweak_mode", False):
        return False, ("{} is in NLA tweak mode (editing a strip's action): leave it first (NLA Editor > Edit > Stop "
                       "Tweaking Strip Actions, or Tab), then Assign Rig.").format(rig_obj.name)
    if not len(st.weapons):
        return False, "Export weapons from Unreal or Unity into this file first."
    if not len(rig_obj.data.bones):
        return False, "{} has no bones: select your character's rig.".format(rig_obj.name)
    kind, right, left, root = detect(rig_obj)
    previous = armory.current_action(rig_obj)
    control = armory.ensure_control(scene)
    global UPDATING
    UPDATING = True
    try:
        st.rig = rig_obj
        st.rig_type = kind
        st.hand_r = right
        st.hand_l = left
        st.root_bone = root
        st.follow = "RIGHT"
    finally:
        UPDATING = False
    weapon = _active_weapon(st)
    # The rig plays the weapon's action from now on (the action it had is kept with a fake user).
    if weapon is not None:
        if weapon.action is None:
            weapon.action = armory.make_weapon_action(weapon.name, weapon.uid)
        armory.UPDATING = True
        try:
            playing = armory.current_action(control)
            action = playing if armory.weapon_of_action(playing) == weapon.uid else weapon.action
            armory.assign_action(rig_obj, action)
            st.active_uid = weapon.uid
            armory.sync_actions(scene)
        finally:
            armory.UPDATING = False
        armory.refresh_visibility(scene)
    if right:
        ok, message = put_in_hand(scene)
    else:
        ok, message = False, ("No hand bones found on {}: pick its Right Hand and Left Hand bones in the Rig panel; "
                              "the weapon goes into the right hand as soon as you pick it.".format(rig_obj.name))
    label = RIG_LABELS.get(kind, kind)
    text = "Assigned {} ({}): right hand {}, left hand {}, root {}.".format(
        rig_obj.name, label, right or "-", left or "-", root or "the armature object (no root bone)")
    if kind == "RIGIFY_METARIG":
        text += " This is a Rigify metarig: generate the rig (Armature tab > Rigify > Generate Rig) and assign the " \
                "generated rig to animate with Rigify's controls."
    text += " " + message
    playing = armory.current_action(rig_obj)
    if previous is not None and previous != playing and armory.weapon_of_action(previous) is None:
        text += " It now plays {}; its own action {} stays in the file (pick it in the Action Editor to go back).".format(
            playing.name if playing else "no action", previous.name)
    return True, text


def remove(scene):
    """Remove Rig: the weapons go back to the origin, the constraints go, the rig keeps its keys."""
    global UPDATING
    st = state.get(scene)
    control = st.control
    rig_obj = st.rig
    if control is not None:
        pose_bone = _control_bone(control)
        for name in common.FOLLOW_CONSTRAINTS.values():
            con = pose_bone.constraints.get(name)
            if con is not None:
                pose_bone.constraints.remove(con)
        pose_bone.matrix_basis = Matrix.Identity(4)
    armory.UPDATING = True
    try:
        action = armory.current_action(rig_obj)
        UPDATING = True
        st.rig = None
        st.rig_type = ""
        st.hand_r = st.hand_l = st.root_bone = ""
        UPDATING = False
        if control is not None and action is not None:
            armory.assign_action(control, action)
        armory.sync_actions(scene)
    finally:
        armory.UPDATING = False
        UPDATING = False
    armory.refresh_visibility(scene)
    _view_changed(scene)
    playing = armory.current_action(rig_obj) if rig_obj is not None else None
    return True, "Rig removed: the weapons are back at the origin{}.".format(
        "" if rig_obj is None else "; {} keeps its keys and still plays {} (pick its own action in the Action Editor "
        "to go back)".format(rig_obj.name, playing.name if playing else "no action"))
