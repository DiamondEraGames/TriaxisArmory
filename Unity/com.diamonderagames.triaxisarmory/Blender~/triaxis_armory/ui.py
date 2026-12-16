"""TriaxisArmory's panel: 3D View > Sidebar (N) > TriaxisArmory. Every button says what it does in its tooltip."""

import os
import shutil
import textwrap

import math

import bpy  # type: ignore
from bpy.props import BoolProperty, EnumProperty, StringProperty  # type: ignore
from mathutils import Vector  # type: ignore

from . import armory, bridge, common, importer, rig, state

_DRAW_CACHE = {"key": None, "groups": {}}


def _wrapped(layout, text, width, icon="NONE"):
    lines = textwrap.wrap(text, max(20, width)) or [""]
    column = layout.column(align=True)
    for index, line in enumerate(lines):
        column.label(text=line, icon=icon if index == 0 else "BLANK1")


def _width(context):
    region = context.region
    scale = context.preferences.view.ui_scale if context.preferences else 1.0
    return int(region.width / (7.0 * scale)) if region is not None else 40


def _copies_by_category(scene, st):
    """{category: [copy object names]} of the shown weapon, cached per import / weapon switch (drawing stays cheap)."""
    key = (scene.as_pointer(), st.revision, st.active_uid, len(bpy.data.objects))
    if _DRAW_CACHE["key"] == key and all(n in bpy.data.objects for names in _DRAW_CACHE["groups"].values()
                                         for n in names):
        return _DRAW_CACHE["groups"]   # (a renamed or deleted copy makes it look again)
    groups = {c: [] for c in common.CATEGORY_IDS}
    for obj in armory.attachment_copies(scene, weapon_uid=st.active_uid):
        groups.setdefault(obj.get(common.P_CATEGORY, "other"), []).append(obj.name)
    library = {a.uid: a.name for a in st.attachments}
    for names in groups.values():
        names.sort(key=lambda n: (library.get(bpy.data.objects[n].get(common.P_ATTACH), n).lower()))
    _DRAW_CACHE["key"] = key
    _DRAW_CACHE["groups"] = groups
    return groups


def _active_weapon(st):
    return state.find_weapon(st, st.active_uid)[1]


def _copy_label(obj, weapon, library):
    """An automatically named copy ('<weapon> - <attachment>', shortened to 60 characters) shows the attachment's own
    full name; a copy the user renamed shows its new name."""
    own = library.get(obj.get(common.P_ATTACH))
    if own:
        auto = common.short("{} - {}".format(weapon.name, own), 60)
        if obj.name == auto or obj.name.startswith(auto + " "):
            return own
    return obj.name.split(" - ", 1)[-1]


# ---------------------------------------------------------------------------------------------------------------------
# Operators
# ---------------------------------------------------------------------------------------------------------------------
class _ArmoryOperator:
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        return context.scene is not None and len(context.scene.triaxis_armory.weapons) > 0


class TRIAXIS_OT_unhide_all(_ArmoryOperator, bpy.types.Operator):
    """Show every weapon and every attachment at once, so you can select many of them and move them together.
Click Show Active Weapon Only to go back"""
    bl_idname = "triaxis_armory.unhide_all"
    bl_label = "Unhide All"

    def execute(self, context):
        armory.set_show_all(context.scene, True)
        self.report({"INFO"}, "Every weapon and attachment is shown.")
        return {"FINISHED"}


class TRIAXIS_OT_show_active_only(_ArmoryOperator, bpy.types.Operator):
    """Hide everything except the weapon whose action is on (and its attachments that are switched on)"""
    bl_idname = "triaxis_armory.show_active_only"
    bl_label = "Show Active Weapon Only"

    def execute(self, context):
        armory.set_show_all(context.scene, False)
        return {"FINISHED"}


class TRIAXIS_OT_select(bpy.types.Operator):
    """Select this object (and make it the active one)"""
    bl_idname = "triaxis_armory.select"
    bl_label = "Select"
    bl_options = {"REGISTER", "UNDO"}

    name: StringProperty()
    extend: BoolProperty(default=False, options={"SKIP_SAVE"})

    def invoke(self, context, event):
        self.extend = event.shift
        return self.execute(context)

    def execute(self, context):
        obj = bpy.data.objects.get(self.name)
        if obj is None:
            return {"CANCELLED"}
        layer = context.view_layer
        if layer.objects.get(obj.name) is None:
            self.report({"WARNING"}, "{} is not in this scene any more (deleted?). Export it again from Unreal or "
                                     "Unity to bring it back.".format(obj.name))
            return {"CANCELLED"}
        if obj.get(common.P_ROLE) == "attachment" and not obj.ta_enabled:
            obj.ta_enabled = True   # selecting a switched-off attachment switches it on: its eye shows it
        if context.mode != "OBJECT" and context.active_object is not None:
            bpy.ops.object.mode_set(mode="OBJECT")
        if not self.extend:
            for other in context.selected_objects:
                other.select_set(False)
        if obj.hide_get(view_layer=layer):
            obj.hide_set(False, view_layer=layer)
        obj.select_set(True, view_layer=layer)
        layer.objects.active = obj
        return {"FINISHED"}


class TRIAXIS_OT_category_visibility(_ArmoryOperator, bpy.types.Operator):
    """Show or hide every attachment of this kind on the shown weapon"""
    bl_idname = "triaxis_armory.category_visibility"
    bl_label = "Show or Hide This Kind"

    category: StringProperty()
    show: BoolProperty(default=True)

    @classmethod
    def description(cls, _context, properties):
        kind = common.CATEGORY_LABEL.get(properties.category, "attachments").lower()
        if properties.show:
            return "Show every one of the {} on the shown weapon".format(kind)
        return "Hide every one of the {} on the shown weapon (they stay in the file)".format(kind)

    def execute(self, context):
        st = context.scene.triaxis_armory
        armory.UPDATING = True
        try:
            for obj in armory.attachment_copies(context.scene, weapon_uid=st.active_uid):
                if obj.get(common.P_CATEGORY) == self.category:
                    obj.ta_enabled = self.show
        finally:
            armory.UPDATING = False
        armory.refresh_visibility(context.scene)
        return {"FINISHED"}


class TRIAXIS_OT_reset_attachments(_ArmoryOperator, bpy.types.Operator):
    """Put the shown weapon's attachments back in their automatic places around it (this undoes moves you made to
them; Ctrl+Z brings the moves back)"""
    bl_idname = "triaxis_armory.reset_attachments"
    bl_label = "Reset Attachment Places"

    def execute(self, context):
        st = context.scene.triaxis_armory
        weapon = _active_weapon(st)
        if weapon is None:
            return {"CANCELLED"}
        moved = importer.place_attachments(context.scene, weapon, reset=True)
        self.report({"INFO"}, "{} attachment(s) of {} back in place.".format(moved, weapon.name))
        return {"FINISHED"}


class TRIAXIS_OT_frame_weapon(_ArmoryOperator, bpy.types.Operator):
    """Zoom the 3D View onto the shown weapon"""
    bl_idname = "triaxis_armory.frame_weapon"
    bl_label = "Frame Weapon"

    def execute(self, context):
        st = context.scene.triaxis_armory
        weapon = _active_weapon(st)
        if weapon is None or weapon.root is None:
            return {"CANCELLED"}
        objs = [weapon.mesh or weapon.root] + [o for o in armory.attachment_copies(context.scene, weapon.uid)
                                                if o.visible_get()]
        frame_objects(context, objs)
        return {"FINISHED"}


def frame_objects(context, objs):
    """Zooms the 3D View onto objs without touching the selection or the mode (an animator stays in Pose Mode)."""
    area = context.area
    if area is None or area.type != "VIEW_3D":
        return
    space = area.spaces.active
    view = getattr(context, "region_data", None) or space.region_3d
    depsgraph = context.evaluated_depsgraph_get()
    points = []
    for obj in objs:
        if obj is None or not obj.visible_get():
            continue
        evaluated = obj.evaluated_get(depsgraph)
        points.extend(evaluated.matrix_world @ Vector(corner) for corner in evaluated.bound_box)
    if not points or view is None:
        return
    lo = Vector([min(p[i] for p in points) for i in range(3)])
    hi = Vector([max(p[i] for p in points) for i in range(3)])
    radius = max((hi - lo).length * 0.5, 0.05)
    if view.view_perspective == "CAMERA":
        view.view_perspective = "PERSP"
    view.view_location = (lo + hi) * 0.5
    half_angle = math.atan(36.0 / (2.0 * max(space.lens, 1.0)))   # what View Selected fits (36 mm sensor)
    view.view_distance = radius / math.sin(half_angle) * 1.1


class TRIAXIS_OT_assign_rig(bpy.types.Operator):
    """Put the weapons in the right hand of the character armature you selected (Auto-Rig Pro, Rigify, the Unreal
Mannequin, Mixamo or any rig with hand bones). Its bones and constraints are not changed; it plays the shown weapon's
action from now on (its own action stays in the file)"""
    bl_idname = "triaxis_armory.assign_rig"
    bl_label = "Assign Rig"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        obj = context.active_object
        if context.scene is None or not len(context.scene.triaxis_armory.weapons):
            cls.poll_message_set("Export weapons from Unreal or Unity into this file first")
            return False
        if obj is None or obj.type != "ARMATURE" or obj.get(common.P_ROLE) is not None:
            cls.poll_message_set("Select your character's armature first (click it in the viewport or the Outliner)")
            return False
        return True

    def execute(self, context):
        # Edit Mode: leave it, so the bone changes reach the armature; Pose Mode stays (the animator keeps posing).
        if context.mode == "EDIT_ARMATURE":
            bpy.ops.object.mode_set(mode="POSE")
        elif context.mode not in ("OBJECT", "POSE"):
            bpy.ops.object.mode_set(mode="OBJECT")
        ok, message = rig.assign(context.scene, context.active_object)
        found = ok and context.scene.triaxis_armory.hand_r
        self.report({"INFO"} if found else ({"WARNING"} if ok else {"ERROR"}), message)
        return {"FINISHED"} if ok else {"CANCELLED"}


class TRIAXIS_OT_remove_rig(bpy.types.Operator):
    """Take the weapons out of the rig's hand: they go back to the origin. The rig and its actions stay as they are"""
    bl_idname = "triaxis_armory.remove_rig"
    bl_label = "Remove Rig"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        return context.scene is not None and context.scene.triaxis_armory.rig is not None

    def execute(self, context):
        ok, message = rig.remove(context.scene)
        self.report({"INFO"}, message)
        return {"FINISHED"}


class TRIAXIS_OT_put_in_hand(bpy.types.Operator):
    """Move the weapon into the followed hand again: grip in the palm, barrel along the character's front.
Use it after changing the hand bone or when the weapon drifted"""
    bl_idname = "triaxis_armory.put_in_hand"
    bl_label = "Put Weapon in Hand"
    bl_options = {"REGISTER", "UNDO"}

    @classmethod
    def poll(cls, context):
        return context.scene is not None and context.scene.triaxis_armory.rig is not None

    def execute(self, context):
        ok, message = rig.put_in_hand(context.scene)
        self.report({"INFO"} if ok else {"ERROR"}, message)
        return {"FINISHED"} if ok else {"CANCELLED"}


class TRIAXIS_OT_select_control(_ArmoryOperator, bpy.types.Operator):
    """Select the weapon control (the yellow rings) in Pose Mode. Move or rotate it to move the weapon; press I to
key it in the current action"""
    bl_idname = "triaxis_armory.select_control"
    bl_label = "Select Weapon Control"

    with_rig: BoolProperty(default=False, options={"SKIP_SAVE"})

    @classmethod
    def description(cls, _context, properties):
        if properties.with_rig:
            return ("Select the rig and the weapon control together in Pose Mode, to pose and key the hands and the "
                    "weapon in one go (press I)")
        return cls.__doc__

    def execute(self, context):
        st = context.scene.triaxis_armory
        control = armory.ensure_control(context.scene)
        layer = context.view_layer
        if context.mode != "OBJECT" and context.active_object is not None:
            bpy.ops.object.mode_set(mode="OBJECT")
        for obj in context.selected_objects:
            obj.select_set(False)
        objs = [control]
        if self.with_rig and st.rig is not None:
            objs.insert(0, st.rig)
        for obj in objs:
            obj.hide_set(False, view_layer=layer)
            obj.select_set(True, view_layer=layer)
        layer.objects.active = st.rig if self.with_rig and st.rig is not None else control
        bpy.ops.object.mode_set(mode="POSE")
        for bone in control.pose.bones:
            if hasattr(bone, "select"):
                bone.select = bone.name == common.CONTROL_BONE
            else:
                bone.bone.select = bone.name == common.CONTROL_BONE
        control.data.bones.active = control.data.bones.get(common.CONTROL_BONE)
        return {"FINISHED"}


class TRIAXIS_OT_install(bpy.types.Operator):
    """Copy TriaxisArmory into this Blender's add-ons and switch it on, so it loads every time you start Blender
(Unreal and Unity can then send imports to a Blender you opened yourself)"""
    bl_idname = "triaxis_armory.install"
    bl_label = "Install in This Blender"

    def execute(self, context):
        import addon_utils
        source = os.path.dirname(os.path.abspath(__file__))
        target_root = bpy.utils.user_resource("SCRIPTS", path="addons", create=True)
        target = os.path.join(target_root, "triaxis_armory")
        if os.path.normcase(os.path.abspath(source)) != os.path.normcase(os.path.abspath(target)):
            if os.path.isdir(target):
                shutil.rmtree(target, ignore_errors=True)
            shutil.copytree(source, target, ignore=shutil.ignore_patterns("__pycache__", "*.pyc"))
        addon_utils.enable("triaxis_armory", default_set=True, persistent=True)
        try:
            bpy.ops.wm.save_userpref()
        except RuntimeError:
            pass
        self.report({"INFO"}, "TriaxisArmory is installed in {} and switched on.".format(target))
        return {"FINISHED"}


# ---------------------------------------------------------------------------------------------------------------------
# Panels
# ---------------------------------------------------------------------------------------------------------------------
class TRIAXIS_UL_weapons(bpy.types.UIList):
    """The weapons in this file. Click one to show it and play its action (on the rig once one is assigned)"""

    def draw_item(self, context, layout, data, item, icon, active_data, active_propname, index=0, flt_flag=0):
        st = context.scene.triaxis_armory
        shown = item.uid == st.active_uid
        row = layout.row(align=True)
        row.label(text=item.name, icon="ARMATURE_DATA" if item.skeletal else "MESH_DATA")
        sub = row.row()
        sub.alignment = "RIGHT"
        sub.label(text="", icon="HIDE_OFF" if shown or st.show_all else "BLANK1")


class TRIAXIS_PT_main(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "TriaxisArmory"
    bl_label = "TriaxisArmory"

    def draw_header(self, context):
        self.layout.label(text="", icon="MOD_ARMATURE")

    def draw(self, context):
        layout = self.layout
        scene = context.scene
        st = scene.triaxis_armory
        width = _width(context)
        if not len(st.weapons):
            box = layout.box()
            elsewhere = [sc.name for sc in bpy.data.scenes if sc != scene and hasattr(sc, "triaxis_armory")
                         and len(sc.triaxis_armory.weapons)]
            if elsewhere:
                _wrapped(box, "No weapons in this scene: they are in scene {} (each scene has its own armory)."
                         .format(", ".join(elsewhere)), width, icon="INFO")
                return
            _wrapped(box, "No weapons in this file yet.", width, icon="INFO")
            _wrapped(box, "In Unreal (Content Browser) or Unity (Project window), select your weapons, right-click > "
                          "TriaxisArmory > Export Weapons to Blender and pick this .blend file.", width)
            if len(st.attachments):
                _wrapped(box, "{} attachment(s) are waiting for weapons: every weapon you export gets them."
                         .format(len(st.attachments)), width, icon="LINKED")
            return
        layout.label(text="Weapons ({})".format(len(st.weapons)), icon="ARMATURE_DATA")
        layout.template_list("TRIAXIS_UL_weapons", "", st, "weapons", st, "active_index",
                             rows=min(8, max(3, len(st.weapons))))
        weapon = _active_weapon(st)
        holder = armory.action_holder(scene)
        playing = armory.current_action(holder)
        if weapon is not None:
            box = layout.box()
            row = box.row()
            row.label(text=weapon.name, icon="HIDE_OFF")
            row.operator(TRIAXIS_OT_frame_weapon.bl_idname, text="", icon="ZOOM_SELECTED")
            row.operator(TRIAXIS_OT_select.bl_idname, text="", icon="RESTRICT_SELECT_OFF").name = weapon.root.name \
                if weapon.root is not None else ""
            holder_name = holder.name if holder is not None else "-"
            box.label(text="Action: {} (on {})".format(playing.name if playing else "none", holder_name),
                      icon="ACTION")
        row = layout.row()
        row.scale_y = 1.4
        if st.show_all:
            row.operator(TRIAXIS_OT_show_active_only.bl_idname, icon="HIDE_ON")
        else:
            row.operator(TRIAXIS_OT_unhide_all.bl_idname, icon="HIDE_OFF")
        layout.prop(st, "show_sockets")
        if st.last_import:
            layout.label(text=st.last_import, icon="IMPORT")


class TRIAXIS_PT_attachments(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "TriaxisArmory"
    bl_label = "Attachments"
    bl_parent_id = "TRIAXIS_PT_main"

    @classmethod
    def poll(cls, context):
        return len(context.scene.triaxis_armory.weapons) > 0

    def draw(self, context):
        layout = self.layout
        scene = context.scene
        st = scene.triaxis_armory
        width = _width(context)
        weapon = _active_weapon(st)
        if weapon is None:
            return
        if not len(st.attachments):
            _wrapped(layout, "No attachments yet. In Unreal or Unity, select attachments, right-click > "
                             "TriaxisArmory > Export Scopes (Muzzles, Grips, ...) to Blender and pick this file.", width,
                     icon="INFO")
            return
        groups = _copies_by_category(scene, st)
        library = {a.uid: a.name for a in st.attachments}
        for category in common.CATEGORY_IDS:
            names = [n for n in groups.get(category, []) if n in bpy.data.objects]
            if not names:
                continue
            box = layout.box()
            header = box.row(align=True)
            header.label(text="{} ({})".format(common.CATEGORY_LABEL[category], len(names)))
            op = header.operator(TRIAXIS_OT_category_visibility.bl_idname, text="", icon="HIDE_OFF")
            op.category, op.show = category, True
            op = header.operator(TRIAXIS_OT_category_visibility.bl_idname, text="", icon="HIDE_ON")
            op.category, op.show = category, False
            column = box.column(align=True)
            for name in names:
                obj = bpy.data.objects[name]
                row = column.row(align=True)
                row.prop(obj, "ta_enabled", text="", icon="HIDE_OFF" if obj.ta_enabled else "HIDE_ON", emboss=False)
                label = _copy_label(obj, weapon, library)
                row.operator(TRIAXIS_OT_select.bl_idname, text=label, emboss=False).name = name
        layout.operator(TRIAXIS_OT_reset_attachments.bl_idname, icon="LOOP_BACK")


class TRIAXIS_PT_rig(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "TriaxisArmory"
    bl_label = "Rig"
    bl_parent_id = "TRIAXIS_PT_main"

    @classmethod
    def poll(cls, context):
        return len(context.scene.triaxis_armory.weapons) > 0

    def draw(self, context):
        layout = self.layout
        st = context.scene.triaxis_armory
        width = _width(context)
        if st.rig is None:
            _wrapped(layout, "To animate with a character: import or append your rig and character mesh into this "
                             "file (Auto-Rig Pro, Rigify, Unreal Mannequin, Mixamo, Meshy or any rig with hand "
                             "bones), click the rig's armature, then:", width, icon="INFO")
            row = layout.row()
            row.scale_y = 1.4
            row.operator(TRIAXIS_OT_assign_rig.bl_idname, icon="ARMATURE_DATA")
            layout.operator(TRIAXIS_OT_select_control.bl_idname, icon="BONE_DATA")
            return
        box = layout.box()
        if context.scene.objects.get(st.rig.name) is None:
            _wrapped(box, "{} is not in the scene any more: click X to take the weapons out of its hand, or assign "
                          "another rig.".format(st.rig.name), width, icon="ERROR")
        row = box.row()
        row.label(text="{} ({})".format(st.rig.name, rig.RIG_LABELS.get(st.rig_type, st.rig_type)),
                  icon="OUTLINER_OB_ARMATURE")
        row.operator(TRIAXIS_OT_remove_rig.bl_idname, text="", icon="X")
        column = box.column(align=True)
        column.prop_search(st, "hand_r", st.rig.data, "bones", text="Right Hand")
        column.prop_search(st, "hand_l", st.rig.data, "bones", text="Left Hand")
        column.prop_search(st, "root_bone", st.rig.data, "bones", text="Root")
        if not st.hand_r or not st.hand_l:
            _wrapped(box, "No {} bone found on this rig: pick it above (click the field and type part of its name, "
                          "e.g. hand or wrist). The weapon goes into the right hand once you pick it."
                     .format("hand" if not st.hand_r and not st.hand_l else
                             ("right-hand" if not st.hand_r else "left-hand")), width, icon="ERROR")
        if not st.root_bone:
            _wrapped(box, "Root empty: Free follows the armature object (the whole character).", width, icon="INFO")
        layout.label(text="Weapon Follows:")
        layout.row().prop(st, "follow", expand=True)
        missing = rig.missing_bones(st)
        if missing:
            _wrapped(layout, "Pick the {} bone above to let the weapon follow it.".format(" and ".join(missing)),
                     width, icon="ERROR")
        column = layout.column(align=True)
        column.operator(TRIAXIS_OT_put_in_hand.bl_idname, icon="VIEW_PAN")
        column.operator(TRIAXIS_OT_select_control.bl_idname, icon="BONE_DATA")
        op = column.operator(TRIAXIS_OT_select_control.bl_idname, text="Pose Rig + Weapon Control", icon="POSE_HLT")
        op.with_rig = True
        if st.rig_type == "RIGIFY_METARIG":
            _wrapped(layout, "This is a Rigify metarig: generate the rig (Armature tab > Rigify > Generate Rig), then "
                             "assign the generated rig.", width, icon="ERROR")


class TRIAXIS_PT_help(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "TriaxisArmory"
    bl_label = "How It Works"
    bl_parent_id = "TRIAXIS_PT_main"
    bl_options = {"DEFAULT_CLOSED"}

    def draw(self, context):
        width = _width(context)
        steps = (
            "1. Unreal (Content Browser) or Unity (Project window): select weapons > right-click > TriaxisArmory > "
            "Export Weapons to Blender > pick a .blend (an existing one or a new name).",
            "2. Each weapon sits at the origin with its own action. Pick an action in the Action Editor (or click a "
            "weapon above) and that weapon shows. Nothing is keyed for you.",
            "3. Unreal or Unity: select attachments > TriaxisArmory > Export Scopes / Lasers & Lights / Underbarrels / "
            "Stocks / Grips / Muzzles / Other to Blender > pick the same .blend. Every weapon gets each attachment "
            "next to it: scopes above, muzzles in front, underbarrels under the front, grips under the back, stocks "
            "behind, lasers and lights to the right, other to the left.",
            "4. Move attachments onto their weapon by hand. The eye buttons switch each one on or off.",
            "5. Unhide All shows everything at once for moving many things together.",
            "6. Import your character (Auto-Rig Pro, Rigify, Unreal Mannequin, Mixamo, Meshy or any rig with hand "
            "bones), click its armature, Assign Rig: the weapon goes in the right hand. Weapon Follows switches hands "
            "without a jump on the current frame.",
            "7. Exporting the same assets again updates them here and keeps your work.",
        )
        for step in steps:
            _wrapped(self.layout, step, width)


class TRIAXIS_PT_setup(bpy.types.Panel):
    bl_space_type = "VIEW_3D"
    bl_region_type = "UI"
    bl_category = "TriaxisArmory"
    bl_label = "Setup"
    bl_parent_id = "TRIAXIS_PT_main"
    bl_options = {"DEFAULT_CLOSED"}

    def draw(self, context):
        layout = self.layout
        width = _width(context)
        layout.label(text="Version {}".format(".".join(map(str, common.ADDON_VERSION))))
        layout.label(text="Ready for Unreal and Unity" if bridge.running() else "Not listening to Unreal or Unity",
                     icon="CHECKMARK" if bridge.running() else "ERROR")
        _wrapped(layout, bridge.describe(), width)
        _wrapped(layout, "Unreal and Unity start Blender with TriaxisArmory on their own. Install it here too if you "
                         "want imports to reach a Blender you open yourself.", width)
        layout.operator(TRIAXIS_OT_install.bl_idname, icon="IMPORT")


def reveal(window=None):
    """Opens the 3D View's sidebar and frames the shown weapon (and its shown attachments)."""
    context = bpy.context
    wm = context.window_manager
    window = window or context.window or (wm.windows[0] if len(wm.windows) else None)
    if window is None:
        return
    scene = window.scene
    st = scene.triaxis_armory
    weapon = _active_weapon(st)
    if weapon is None or weapon.root is None:
        return
    objs = [weapon.mesh or weapon.root] + [o for o in armory.attachment_copies(scene, weapon.uid) if o.visible_get()]
    for area in window.screen.areas:
        if area.type != "VIEW_3D":
            continue
        region = next((r for r in area.regions if r.type == "WINDOW"), None)
        if region is None:
            continue
        area.spaces.active.show_region_ui = True
        with context.temp_override(window=window, area=area, region=region):
            try:
                frame_objects(bpy.context, objs)
            except RuntimeError:
                pass
        break


def after_import(result):
    """In a Blender with a window: say what came in and frame the shown weapon."""
    context = bpy.context
    wm = context.window_manager
    lines = [result.get("summary", "")] + [m.splitlines()[0] for m in result.get("messages", []) if m]

    def draw(menu, _context):
        for line in lines:
            menu.layout.label(text=common.short(line, 120))

    window = context.window or (wm.windows[0] if len(wm.windows) else None)
    if window is None:
        return
    with context.temp_override(window=window):
        try:
            wm.popup_menu(draw, title="TriaxisArmory", icon="INFO" if result.get("ok") else "ERROR")
        except RuntimeError:
            pass
    reveal(window)


CLASSES = (
    TRIAXIS_OT_unhide_all, TRIAXIS_OT_show_active_only, TRIAXIS_OT_select, TRIAXIS_OT_category_visibility,
    TRIAXIS_OT_reset_attachments, TRIAXIS_OT_frame_weapon, TRIAXIS_OT_assign_rig, TRIAXIS_OT_remove_rig,
    TRIAXIS_OT_put_in_hand, TRIAXIS_OT_select_control, TRIAXIS_OT_install,
    TRIAXIS_UL_weapons, TRIAXIS_PT_main, TRIAXIS_PT_attachments, TRIAXIS_PT_rig, TRIAXIS_PT_help, TRIAXIS_PT_setup,
)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)


def unregister():
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)
