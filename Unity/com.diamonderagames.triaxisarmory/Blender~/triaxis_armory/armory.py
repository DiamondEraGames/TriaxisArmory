# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""The armory at work: the weapon control, which weapon is shown, and how the Action Editor switches weapons.

- Every weapon sits at the origin, parented to one bone, TA_Weapon of the armature TA_WeaponControl. Move that bone and
  every weapon moves; after Assign Rig it follows the rig's hand.
- Every weapon has its own action, tagged with the weapon (custom property ta_weapon); copies of it (Duplicate in the
  Action Editor) keep the tag. The action on the "holder" (the rig once one is assigned, else the weapon control) says
  which weapon is shown. Picking an action in the Action Editor, or a weapon in the panel's list, switches weapons.
  The Action Editor shows (and changes) the ACTIVE object's action: a weapon's action picked there switches weapons
  whichever object is active (the control, the rig, a weapon's armature or mesh, an attachment, a character's mesh).
- No keyframes are ever made here. The same action goes on the weapon control and on the shown weapon's armature too;
  with Blender's slotted actions (4.4+) each keeps its own channels in it, so one action is one clip for the rig, the
  weapon's place and the weapon's moving parts.
- Unhide All shows everything (to select and move many things at once); Show Active Weapon Only goes back.
"""

import bpy  # type: ignore
from bpy.app.handlers import persistent  # type: ignore
from mathutils import Matrix, Vector  # type: ignore

from . import common, state

UPDATING = False          # set while this module changes things the update callbacks would react to
MIRROR_PREFIX = "TA "     # NLA tracks copied from the holder onto the weapon control and the shown weapon
_SEEN = {}                # scene name -> what the last check saw (_signature: actions, NLA, the active object)
_NOTHING_SEEN = (0, 0, 0, (), 0, 0, 0)
_PENDING = set()          # scene names with a deferred action check


# ---------------------------------------------------------------------------------------------------------------------
# The weapon control
# ---------------------------------------------------------------------------------------------------------------------
def _widget_mesh():
    mesh = bpy.data.meshes.get(common.CONTROL_WIDGET)
    if mesh is not None:
        return mesh
    import math
    verts, edges = [], []
    segments = 32
    for plane in ("XZ", "XY"):
        start = len(verts)
        radius = 1.0 if plane == "XZ" else 0.7
        for i in range(segments):
            a = 2.0 * math.pi * i / segments
            c, s = math.cos(a) * radius, math.sin(a) * radius
            verts.append((c, 0.0, s) if plane == "XZ" else (c, s, 0.0))
            edges.append((start + i, start + (i + 1) % segments))
    mesh = bpy.data.meshes.new(common.CONTROL_WIDGET)
    mesh.from_pydata(verts, edges, [])
    mesh.use_fake_user = True
    return mesh


def _widget_object():
    obj = bpy.data.objects.get(common.CONTROL_WIDGET)
    if obj is None:
        obj = bpy.data.objects.new(common.CONTROL_WIDGET, _widget_mesh())
        obj.use_fake_user = True
    return obj


def ensure_control(scene):
    """The weapon control armature (made on first use) at the origin, its bone TA_Weapon resting there."""
    st = state.get(scene)
    control = st.control
    if control is not None and control.name in bpy.data.objects and control.type == "ARMATURE" \
            and control.data.bones.get(common.CONTROL_BONE) is not None:
        if scene.objects.get(control.name) is None:
            common.link_only(control, common.controls_collection(scene))
        _hang_weapons(st, control)
        return control
    data = bpy.data.armatures.new(common.CONTROL_OBJECT)
    control = bpy.data.objects.new(common.CONTROL_OBJECT, data)
    control[common.P_ROLE] = "control"
    common.link_only(control, common.controls_collection(scene))
    control.show_in_front = True
    data.display_type = "WIRE"
    with _edit_mode(scene, control):
        bone = data.edit_bones.new(common.CONTROL_BONE)
        bone.head = (0.0, 0.0, 0.0)
        bone.tail = (0.0, 0.12, 0.0)
        bone.roll = 0.0
    pose_bone = control.pose.bones[common.CONTROL_BONE]
    pose_bone.custom_shape = _widget_object()
    pose_bone.rotation_mode = "XYZ"
    if hasattr(pose_bone, "color"):
        pose_bone.color.palette = "THEME09"
    if hasattr(data.bones[common.CONTROL_BONE], "color"):
        data.bones[common.CONTROL_BONE].color.palette = "THEME09"
    for attr in ("lock_location", "lock_rotation", "lock_scale"):
        setattr(control, attr, (True, True, True))
    st.control = control
    _hang_weapons(st, control)
    return control


def _hang_weapons(st, control):
    """Every weapon hangs on the control's bone (again, after the control was deleted and made anew)."""
    for weapon in st.weapons:
        root = weapon.root
        if root is not None and (root.parent != control or root.parent_type != "BONE"
                                 or root.parent_bone != common.CONTROL_BONE):
            parent_to_bone(root, control, common.CONTROL_BONE)


class _edit_mode:
    """Edit Mode on one armature for a moment (bones can only be made there), whatever mode the user was in."""

    def __init__(self, scene, obj):
        self.scene, self.obj = scene, obj

    def __enter__(self):
        layer = common.view_layer_of(self.scene)
        self.layer = layer
        self.temp_linked = False
        self.previous_active = layer.objects.active
        self.previous_mode = self.previous_active.mode if self.previous_active is not None else "OBJECT"
        if self.previous_active is not None and self.previous_active.mode != "OBJECT":
            _mode_set(self.scene, self.previous_active, "OBJECT")
        self.was_hide_viewport = self.obj.hide_viewport
        try:
            self._enter_edit(layer)
        except RuntimeError:
            # Not in the view layer: its collection is excluded (or it is in no collection of the scene). Edit Mode
            # needs it there, so it joins the scene's own collection for a moment.
            self.scene.collection.objects.link(self.obj)
            self.temp_linked = True
            self._enter_edit(layer)
        return self

    def _enter_edit(self, layer):
        self.was_hidden = self.obj.hide_get(view_layer=layer)
        self.obj.hide_set(False, view_layer=layer)
        self.obj.hide_viewport = False
        _mode_set(self.scene, self.obj, "EDIT")

    def __exit__(self, *exc):
        _mode_set(self.scene, self.obj, "OBJECT")
        self.obj.hide_set(self.was_hidden, view_layer=self.layer)
        self.obj.hide_viewport = self.was_hide_viewport
        if self.temp_linked:
            self.scene.collection.objects.unlink(self.obj)
        previous = self.previous_active
        if previous is not None and previous.name in bpy.data.objects:
            self.layer.objects.active = previous
            if self.previous_mode not in ("OBJECT",) and previous.mode != self.previous_mode:
                try:
                    _mode_set(self.scene, previous, self.previous_mode)
                except RuntimeError:
                    pass
        return False


def _mode_set(scene, obj, mode):
    layer = common.view_layer_of(scene)
    layer.objects.active = obj
    window = getattr(bpy.context, "window", None)
    if window is None:
        wm = getattr(bpy.context, "window_manager", None)
        window = wm.windows[0] if wm is not None and len(wm.windows) else None
    override = {"scene": scene, "view_layer": layer, "active_object": obj, "object": obj}
    if window is not None:
        override["window"] = window
    with bpy.context.temp_override(**override):
        bpy.ops.object.mode_set(mode=mode)


def bone_rest_tail(armature_obj, bone_name):
    """A bone's rest matrix at its tail, in the armature's space: what a child parented to the bone hangs from."""
    bone = armature_obj.data.bones[bone_name]
    return bone.matrix_local @ Matrix.Translation(Vector((0.0, bone.length, 0.0)))


def parent_to_bone(obj, armature_obj, bone_name, basis=None):
    """Parents obj to a bone so that obj.matrix_basis is its place relative to the bone's REST: at rest the object sits
    exactly at `basis` in the armature's space, and it follows the bone's pose from there."""
    obj.parent = armature_obj
    obj.parent_type = "BONE"
    obj.parent_bone = bone_name
    obj.matrix_parent_inverse = bone_rest_tail(armature_obj, bone_name).inverted()
    obj.matrix_basis = basis if basis is not None else Matrix.Identity(4)


def parent_to_object(obj, parent, basis=None):
    obj.parent = parent
    obj.parent_type = "OBJECT"
    obj.matrix_parent_inverse = Matrix.Identity(4)
    obj.matrix_basis = basis if basis is not None else Matrix.Identity(4)


# ---------------------------------------------------------------------------------------------------------------------
# Actions
# ---------------------------------------------------------------------------------------------------------------------
def action_holder(scene):
    st = state.get(scene)
    if st.rig is not None and scene.objects.get(st.rig.name) is not None:
        return st.rig
    return st.control


def current_action(obj):
    if obj is None or obj.animation_data is None:
        return None
    return obj.animation_data.action


def assign_action(obj, action):
    """Puts action on obj (keeping the action it had: fake user). Slotted actions pick obj's own slot when it has one."""
    if obj is None:
        return
    if action is None and obj.animation_data is None:
        return
    data = obj.animation_data or obj.animation_data_create()
    if data.action == action:
        return
    if getattr(data, "use_tweak_mode", False):
        try:
            data.use_tweak_mode = False   # NLA tweak mode (Tab) locks the action: leave it first
        except (RuntimeError, AttributeError, TypeError):
            return
        if data.action == action:
            return
    if action is not None and obj.get(common.P_ROLE) is None and action.get(common.P_WEAPON):
        reserve_character_slot(action, obj)     # the character (a rig, not one of ours) takes the first slot
    common.fake_user(data.action)
    data.action = action
    pick_slot(obj)


def pick_slot(obj):
    """Slotted actions (4.4+): obj plays its own slot of its action. A character's own clip with a single slot (an FBX's
    or glTF's "Slot") is the character's even when the rig last played another slot name (a weapon action's)."""
    data = obj.animation_data if obj is not None else None
    action = data.action if data is not None else None
    if action is None or not hasattr(data, "action_slot") or not hasattr(action, "slots"):
        return
    wanted = "OB" + obj.name
    slot = next((s for s in action.slots if s.identifier == wanted), None)
    if slot is None and data.action_slot is None and not action.get(common.P_WEAPON) and obj.get(common.P_ROLE) is None:
        own = [s for s in action.slots if getattr(s, "target_id_type", "OBJECT") in ("OBJECT", "UNSPECIFIED")]
        if len(own) == 1:
            slot = own[0]
    if slot is not None and data.action_slot != slot:
        try:
            data.action_slot = slot
        except (TypeError, RuntimeError, AttributeError):
            pass


def has_channels(action):
    """True when the action animates anything (an empty one was just made)."""
    if action is None:
        return False
    for layer in getattr(action, "layers", []):
        for strip in layer.strips:
            for bag in getattr(strip, "channelbags", []):
                if len(bag.fcurves):
                    return True
    try:
        return len(action.fcurves) > 0
    except AttributeError:
        return False


def weapon_of_action(action):
    return action.get(common.P_WEAPON) if action is not None else None


CHARACTER_SLOT = "TA_Character"


def reserve_character_slot(action, rig_obj=None):
    """Slotted actions (4.4+): the character's slot is the action's FIRST slot, whatever is keyed first (the gun's
    parts, the weapon control). Exporters that take one slot per action, such as Auto-Rig Pro's game-engine export when
    it exports several actions (Only Active off: "first slot"), then export the character's animation, not the gun's.
    A new weapon action gets an empty placeholder slot; the first rig that plays it takes it over (renamed to the rig)."""
    slots = getattr(action, "slots", None)
    if slots is None:
        return
    try:
        if rig_obj is None:
            if not len(slots):
                slots.new(id_type="OBJECT", name=CHARACTER_SLOT)
            return
        if any(s.identifier == "OB" + rig_obj.name for s in slots):
            return
        if len(slots) and slots[0].name_display == CHARACTER_SLOT:
            slots[0].name_display = rig_obj.name
        elif not len(slots):
            slots.new(id_type="OBJECT", name=rig_obj.name)
    except (TypeError, RuntimeError, AttributeError) as error:
        common.log("could not reserve the character's slot in {}: {}".format(action.name, error))


def make_weapon_action(name, uid):
    action = bpy.data.actions.new(name)
    action[common.P_WEAPON] = uid
    action.use_fake_user = True
    reserve_character_slot(action)
    if not hasattr(action, "slots") and hasattr(action, "id_root"):
        # Blender before 4.4 lists an action for objects by its id_root (4.4+ would add a "Legacy Slot" for it).
        try:
            action.id_root = "OBJECT"
        except (TypeError, AttributeError):
            pass
    return action


def sync_actions(scene):
    """The holder's action (and its NLA strips) go on the weapon control and on the shown weapon's armature; hidden
    weapons rest."""
    st = state.get(scene)
    holder = action_holder(scene)
    action = current_action(holder)
    if st.control is not None and st.control != holder:
        assign_action(st.control, action)
        _mirror_nla(holder, st.control)
    for weapon in st.weapons:
        root = weapon.root
        if root is None or root.type != "ARMATURE":
            continue
        shown = weapon.uid == st.active_uid
        assign_action(root, action if shown else None)
        _mirror_nla(holder if shown else None, root)
    _sync_camera(scene, st, action)
    _clear_strays(scene, st, holder)
    _remember(scene)


def _sync_camera(scene, st, action):
    """The game view's camera plays the holder's action too, in its own slot only: with no keys of its own it plays
    nothing (never the character's slot)."""
    camera = st.camera
    if camera is None or camera.name not in bpy.data.objects or scene.objects.get(camera.name) is None:
        return
    assign_action(camera, action)
    data = camera.animation_data
    slot = getattr(data, "action_slot", None) if data is not None else None
    if slot is not None and slot.identifier != "OB" + camera.name:
        try:
            data.action_slot = None
        except (TypeError, RuntimeError, AttributeError):
            pass


def _plays_holder_action(st, obj):
    """The objects sync_actions puts the holder's action on: the weapon control, the shown weapon's armature and the
    game view's camera."""
    if obj is None:
        return False
    if obj == st.control or obj == st.camera:
        return True
    return obj.type == "ARMATURE" and obj == _active_root(st)


def _clear_strays(scene, st, holder):
    """TriaxisArmory's other objects (weapon meshes and parts, sockets, attachments, hidden weapons' armatures) never
    keep a weapon's action: one picked on them went to the holder (a file from 1.1.1 or older may still have one)."""
    for obj in armory_objects(scene):
        if obj == holder or obj == st.control or obj == st.camera \
                or (obj.get(common.P_ROLE) == "weapon" and obj.type == "ARMATURE"):
            continue
        if weapon_of_action(current_action(obj)):
            _put_back(obj, None)


def _put_back(obj, previous):
    """obj plays `previous` again (None: no action; its empty animation data goes too)."""
    data = obj.animation_data if obj is not None else None
    if data is None or getattr(data, "use_tweak_mode", False):
        return
    try:
        data.action = previous
    except (TypeError, RuntimeError, AttributeError) as error:
        common.log("could not give {} its action back: {}".format(obj.name, error))
        return
    if previous is not None:
        pick_slot(obj)
    elif not len(data.nla_tracks) and not len(data.drivers):
        obj.animation_data_clear()


def _action_by_pointer(pointer):
    if not pointer:
        return None
    return next((a for a in bpy.data.actions if a.as_pointer() == pointer), None)


def _active_object(scene):
    layer = common.view_layer_of(scene)
    return layer.objects.active if layer is not None else None


def _source_tracks(obj):
    data = obj.animation_data if obj is not None else None
    if data is None:
        return []
    return [t for t in data.nla_tracks if not t.name.startswith(MIRROR_PREFIX)]


def _nla_signature(obj):
    """What the holder's NLA plays (a change re-mirrors it)."""
    return tuple((t.name, t.mute, tuple((_pointer(s.action), round(s.frame_start, 3), round(s.frame_end, 3),
                                         round(s.action_frame_start, 3), round(s.action_frame_end, 3),
                                         round(s.scale, 4), round(s.repeat, 4), s.mute, s.blend_type,
                                         s.extrapolation, round(s.influence, 4)) for s in t.strips))
                 for t in _source_tracks(obj))


def _mirror_nla(source, target):
    """target plays source's (unmuted) NLA strips too, each object its own slot of the strip's action."""
    if target is None or target == source:
        return
    wanted = [t for t in _source_tracks(source) if not t.mute]
    data = target.animation_data
    if data is None:
        if not wanted:
            return
        data = target.animation_data_create()
    if getattr(data, "use_tweak_mode", False):
        return
    for track in [t for t in data.nla_tracks if t.name.startswith(MIRROR_PREFIX)]:
        data.nla_tracks.remove(track)
    for track in wanted:
        copy = data.nla_tracks.new()
        copy.name = MIRROR_PREFIX + track.name
        for strip in track.strips:
            if strip.action is None:
                continue
            try:
                new = copy.strips.new(strip.name, int(round(strip.frame_start)), strip.action)
            except RuntimeError:
                continue
            for attr in ("action_frame_start", "action_frame_end", "scale", "repeat", "blend_type",
                         "extrapolation", "use_reverse", "mute", "blend_in", "blend_out", "use_auto_blend",
                         "influence", "use_animated_influence"):
                try:
                    setattr(new, attr, getattr(strip, attr))
                except (AttributeError, TypeError, RuntimeError):
                    pass
            if hasattr(new, "action_slot") and hasattr(strip.action, "slots"):
                slot = next((s for s in strip.action.slots if s.identifier == "OB" + target.name), None)
                if slot is not None:
                    try:
                        new.action_slot = slot
                    except (TypeError, RuntimeError, AttributeError):
                        pass


def _pointer(action):
    return action.as_pointer() if action is not None else 0


def _remember(scene):
    _SEEN[scene.name] = _signature(scene)


def _active_root(st):
    index, weapon = state.find_weapon(st, st.active_uid)
    return weapon.root if weapon is not None else None


# ---------------------------------------------------------------------------------------------------------------------
# Showing weapons
# ---------------------------------------------------------------------------------------------------------------------
def activate_weapon(scene, uid, from_list=False):
    """Shows the weapon `uid` (hides the others) and puts its action on the holder unless the holder already plays one
    of its actions (a copy like AKM_Reload stays)."""
    global UPDATING
    st = state.get(scene)
    index, weapon = state.find_weapon(st, uid)
    if weapon is None:
        return False
    UPDATING = True
    try:
        st.active_uid = uid
        if st.active_index != index:
            st.active_index = index
        holder = action_holder(scene)
        playing = current_action(holder)
        if weapon_of_action(playing) != uid:
            if weapon.action is None or weapon.action.name not in bpy.data.actions:
                weapon.action = make_weapon_action(weapon.name, uid)
            assign_action(holder, weapon.action)
        sync_actions(scene)
    finally:
        UPDATING = False
    refresh_visibility(scene)
    return True


def armory_objects(scene):
    """TriaxisArmory's objects in the scene, wherever the user moved them (identity is their ta_role)."""
    return [o for o in scene.objects if o.get(common.P_ROLE) is not None]


def refresh_visibility(scene):
    """Applies the rules: the active weapon (or everything after Unhide All), its shown attachments, sockets on demand."""
    st = state.get(scene)
    layer = common.view_layer_of(scene)
    active = st.active_uid
    show_all = st.show_all
    for obj in armory_objects(scene):
        role = obj.get(common.P_ROLE)
        uid = obj.get(common.P_WEAPON)
        if role == "control":
            common.set_hidden(obj, False, layer)
            continue
        mine = show_all or uid == active
        if role in ("weapon", "weapon_mesh", "weapon_part"):
            hidden = not mine
        elif role == "socket":
            hidden = not (mine and st.show_sockets)
        elif role in ("attachment", "attachment_mesh"):
            top = obj if role == "attachment" else (obj.parent or obj)
            hidden = not (show_all or (uid == active and getattr(top, "ta_enabled", True)))
        else:
            continue
        common.set_hidden(obj, hidden, layer)
    common.tag_redraw_all()
    if st.camera is not None:
        from . import view
        view.refresh(scene)   # another weapon or another scope is shown: the game view follows


def set_show_all(scene, show_all):
    st = state.get(scene)
    st.show_all = show_all
    refresh_visibility(scene)


def attachment_copies(scene, weapon_uid=None, attachment_uid=None):
    result = []
    for obj in armory_objects(scene):
        if obj.get(common.P_ROLE) != "attachment":
            continue
        if weapon_uid is not None and obj.get(common.P_WEAPON) != weapon_uid:
            continue
        if attachment_uid is not None and obj.get(common.P_ATTACH) != attachment_uid:
            continue
        result.append(obj)
    return result


# ---------------------------------------------------------------------------------------------------------------------
# Following the Action Editor
# ---------------------------------------------------------------------------------------------------------------------
def check_actions(scene):
    """Runs after the user changed an action somewhere (or made another object active): the holder's action wins; an
    action picked on the weapon control or the shown weapon's armature is taken over by the holder; a weapon's action
    picked on any other active object (the Action Editor shows the ACTIVE object's action, so it may be a weapon's mesh,
    an attachment or a character's mesh) shows that weapon too."""
    global UPDATING
    st = state.get(scene)
    if not len(st.weapons):
        return
    holder = action_holder(scene)
    pick_slot(holder)   # an action picked in the Action Editor: the rig plays its own slot of it
    seen = _SEEN.get(scene.name) or _NOTHING_SEEN
    holder_action = current_action(holder)
    picked_on = None
    if _pointer(holder_action) == seen[0]:
        for obj, slot in ((st.control, 1), (_active_root(st), 2), (st.camera, 6)):
            if obj is None or obj == holder or not _plays_holder_action(st, obj):
                continue
            action = current_action(obj)
            if _pointer(action) != seen[slot] and action is not None:
                assign_action(holder, action)
                holder_action, picked_on = action, obj
                break
        else:
            action = _picked_on_active(scene, st, holder, seen)
            if action is not None:
                assign_action(holder, action)
                holder_action, picked_on = action, _active_object(scene)
    uid = weapon_of_action(holder_action)
    if holder_action is not None and not uid and st.active_uid and not has_channels(holder_action) \
            and getattr(holder_action, "library", None) is None:
        holder_action[common.P_WEAPON] = st.active_uid   # made with New in the Action Editor while this weapon showed
        common.fake_user(holder_action)
        uid = st.active_uid
    if uid and uid != st.active_uid and state.find_weapon(st, uid)[1] is not None:
        activate_weapon(scene, uid)
    else:
        UPDATING = True
        try:
            sync_actions(scene)
        finally:
            UPDATING = False
    if picked_on is not None:
        _follow_pick(scene, holder, picked_on, holder_action)
    _remember(scene)


def _picked_on_active(scene, st, holder, seen):
    """A weapon's action the user just picked on the active object (one the holder's action does not go on), else
    None. On TriaxisArmory's own objects it does not stay: they get back the action they had. Another object (a
    character's mesh, a second character) keeps it. Making an object active that already plays one is no pick."""
    active = _active_object(scene)
    if active is None or active == holder or _plays_holder_action(st, active):
        return None
    action = current_action(active)
    uid = weapon_of_action(action)
    if not uid or state.find_weapon(st, uid)[1] is None:
        return None
    same = active.as_pointer() == seen[4]
    ours = active.get(common.P_ROLE) is not None
    if same and _pointer(action) == seen[5]:
        return None
    if not same and not ours:
        return None
    if ours:
        _put_back(active, _action_by_pointer(seen[5]) if same else None)
    return action


def _follow_pick(scene, holder, picked_on, action):
    """After a pick on an object that does not play the picked action (now hidden, or one of ours that never keeps it),
    the holder becomes the active object, so the Action Editor goes on showing the action that was picked. Only in
    Object Mode: Edit and Pose Mode stay as the user left them."""
    layer = common.view_layer_of(scene)
    if holder is None or layer is None or layer.objects.active != picked_on or picked_on.mode != "OBJECT":
        return
    if current_action(picked_on) == action or layer.objects.get(holder.name) is None:
        return
    try:
        picked_on.select_set(False, view_layer=layer)
        holder.select_set(True, view_layer=layer)
    except RuntimeError:
        pass
    layer.objects.active = holder


def _deferred_check(scene_name):
    def run():
        _PENDING.discard(scene_name)
        scene = bpy.data.scenes.get(scene_name)
        if scene is not None:
            try:
                check_actions(scene)
            except Exception as error:  # noqa: BLE001  (a handler must never break the user's session)
                common.log("action check failed: {}".format(error))
        return None
    return run


def _signature(scene):
    """What a check compares: the holder's, the control's and the shown weapon's actions, the holder's NLA, and the
    active object with its action (the one the Action Editor shows)."""
    st = state.get(scene)
    holder = action_holder(scene)
    active = _active_object(scene)
    return (_pointer(current_action(holder)), _pointer(current_action(st.control)),
            _pointer(current_action(_active_root(st))), _nla_signature(holder),
            active.as_pointer() if active is not None else 0, _pointer(current_action(active)),
            _pointer(current_action(st.camera)))


@persistent
def on_depsgraph_update(scene, _depsgraph=None):
    if UPDATING or scene is None or not hasattr(scene, "triaxis_armory"):
        return
    st = scene.triaxis_armory
    if not len(st.weapons):
        return
    if _signature(scene) == _SEEN.get(scene.name):
        return
    if scene.name in _PENDING:
        return
    _PENDING.add(scene.name)
    bpy.app.timers.register(_deferred_check(scene.name), first_interval=0.0)


@persistent
def on_load_post(*_args):
    _SEEN.clear()
    _PENDING.clear()
    for scene in bpy.data.scenes:
        if hasattr(scene, "triaxis_armory") and len(scene.triaxis_armory.weapons):
            _remember(scene)
            # One check once the file is open (it changes nothing that is in order; it takes a weapon's action off
            # objects that never keep one, as a file from 1.1.1 may have).
            _PENDING.add(scene.name)
            bpy.app.timers.register(_deferred_check(scene.name), first_interval=0.0)


def register():
    if on_depsgraph_update not in bpy.app.handlers.depsgraph_update_post:
        bpy.app.handlers.depsgraph_update_post.append(on_depsgraph_update)
    if on_load_post not in bpy.app.handlers.load_post:
        bpy.app.handlers.load_post.append(on_load_post)


def unregister():
    for handlers, fn in ((bpy.app.handlers.depsgraph_update_post, on_depsgraph_update),
                         (bpy.app.handlers.load_post, on_load_post)):
        while fn in handlers:
            handlers.remove(fn)
