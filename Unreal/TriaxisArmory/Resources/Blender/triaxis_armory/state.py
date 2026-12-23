# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""TriaxisArmory's data in the .blend: Scene.triaxis_armory (weapons, attachment library, rig settings) and the
per-object attachment toggle Object.ta_enabled."""

import bpy  # type: ignore
from bpy.props import (BoolProperty, CollectionProperty, EnumProperty, FloatProperty,  # type: ignore
                       FloatVectorProperty, IntProperty, PointerProperty, StringProperty)

from . import common


def _armature_poll(_self, obj):
    return obj is not None and obj.type == "ARMATURE" and obj.get(common.P_ROLE) is None


def _on_active_index(self, context):
    from . import armory
    if armory.UPDATING:
        return
    if 0 <= self.active_index < len(self.weapons):
        armory.activate_weapon(context.scene, self.weapons[self.active_index].uid, from_list=True)


def _on_show_sockets(self, context):
    from . import armory
    armory.refresh_visibility(context.scene)


def _on_follow(self, context):
    from . import rig
    if rig.UPDATING:
        return
    ok, message = rig.set_follow(context.scene, self.follow)
    if not ok:
        rig.show_actual_follow(context.scene)   # the buttons show what the weapon really follows
        common.log(message)
        rig.tell(message)


def _on_bone_names(self, context):
    from . import rig
    if not rig.UPDATING:
        rig.retarget_constraints(context.scene)


def _on_view(self, context):
    """A slider of the game view: the camera follows it."""
    from . import view
    if not view.UPDATING and context is not None and context.scene is not None:
        view.refresh(context.scene)


def _on_fov(self, context):
    from . import view
    if not view.UPDATING:
        self.fov_set = True
        _on_view(self, context)


def _on_dot(self, context):
    common.tag_redraw_all()


def _on_enabled(self, context):
    from . import armory
    scene = context.scene if context is not None else None
    if scene is not None:
        armory.refresh_visibility(scene)


class TA_Socket(bpy.types.PropertyGroup):
    """A socket of an attachment (name = the socket's name), in the attachment's own space (metres)."""
    location: FloatVectorProperty(name="Location", size=3)


class TA_Aim(bpy.types.PropertyGroup):
    """One weapon aimed in through one sight (name = the sight's name)."""
    sight: StringProperty(name="Sight", description="The attachment looked through; empty: the weapon's own sights")
    held: BoolProperty(name="Held")
    matrix: FloatVectorProperty(name="Line", size=16)
    signature: FloatVectorProperty(name="Line on the Weapon", size=6)
    distance: FloatProperty(
        name="Distance", default=15.0, min=0.0, max=200.0, soft_max=60.0, step=10, precision=1, update=_on_view,
        options=set(), description="How far behind the rear sight (or the scope's glass) the eye is, in centimetres")
    height: FloatProperty(
        name="Height", default=0.0, min=-100.0, max=100.0, soft_min=-10.0, soft_max=10.0, step=10, precision=2,
        update=_on_view, options=set(),
        description="Moves the aimed camera up (the weapon sits lower), in centimetres. 0: on the line of the sights")
    side: FloatProperty(
        name="Side", default=0.0, min=-100.0, max=100.0, soft_min=-10.0, soft_max=10.0, step=10, precision=2,
        update=_on_view, options=set(),
        description="Moves the aimed camera right (the weapon sits further left), in centimetres. 0: on the line of the "
                    "sights")
    fov: FloatProperty(name="Aimed FOV", default=76.5, min=5.0, max=170.0, soft_max=120.0, step=100, precision=1,
                       update=_on_view, options=set(),
                       description="Horizontal field of view aimed in, in degrees (lower zooms in)")


class TA_Weapon(bpy.types.PropertyGroup):
    """One weapon of the armory (name = its display name)."""
    uid: StringProperty(name="Source Asset", description="The Unreal or Unity asset this weapon came from")
    asset_name: StringProperty(name="Asset Name")
    root: PointerProperty(type=bpy.types.Object, name="Weapon Object",
                          description="The weapon's top object (its armature, or its mesh when it has no bones)")
    mesh: PointerProperty(type=bpy.types.Object, name="Weapon Mesh")
    action: PointerProperty(type=bpy.types.Action, name="Action",
                            description="The weapon's own action: pick it in the Action Editor to show this weapon")
    forward: FloatVectorProperty(name="Forward", size=3, default=(0.0, -1.0, 0.0))
    up: FloatVectorProperty(name="Up", size=3, default=(0.0, 0.0, 1.0))
    grip: FloatVectorProperty(name="Grip", size=3, default=(0.0, 0.0, 0.0),
                              description="Where the hand holds it, in the weapon's own space (metres)")
    skeletal: BoolProperty(name="Has Bones")
    hip_distance: FloatProperty(
        name="Distance", default=0.0, min=-200.0, max=200.0, soft_min=-30.0, soft_max=30.0, step=10, precision=2,
        update=_on_view, options=set(),
        description="Moves the hip camera back (you see more of the weapon), in centimetres. Each weapon has its own")
    hip_height: FloatProperty(
        name="Height", default=0.0, min=-200.0, max=200.0, soft_min=-30.0, soft_max=30.0, step=10, precision=2,
        update=_on_view, options=set(),
        description="Moves the hip camera up (the weapon sits lower), in centimetres. Each weapon has its own")
    hip_side: FloatProperty(
        name="Side", default=0.0, min=-200.0, max=200.0, soft_min=-30.0, soft_max=30.0, step=10, precision=2,
        update=_on_view, options=set(),
        description="Moves the hip camera right (the weapon sits further left), in centimetres. Each weapon has its own")
    aims: CollectionProperty(type=TA_Aim)


class TA_Attachment(bpy.types.PropertyGroup):
    """One attachment of the library: every weapon gets its own copy (sharing this mesh)."""
    uid: StringProperty(name="Source Asset", description="The Unreal or Unity asset this attachment came from")
    asset_name: StringProperty(name="Asset Name")
    category: StringProperty(name="Kind")
    mesh: PointerProperty(type=bpy.types.Mesh, name="Mesh")
    armature: PointerProperty(type=bpy.types.Armature, name="Armature")
    forward: FloatVectorProperty(name="Forward", size=3, default=(1.0, 0.0, 0.0))
    up: FloatVectorProperty(name="Up", size=3, default=(0.0, 0.0, 1.0))
    sockets: CollectionProperty(type=TA_Socket)


FOLLOW_ITEMS = (
    ("RIGHT", "Right Hand", "The weapon moves with the rig's right hand"),
    ("LEFT", "Left Hand", "The weapon moves with the rig's left hand"),
    ("FREE", "Free", "The weapon stays where you put it and only moves with the whole character (the rig's root)"),
)


class TA_State(bpy.types.PropertyGroup):
    weapons: CollectionProperty(type=TA_Weapon)
    attachments: CollectionProperty(type=TA_Attachment)
    active_index: IntProperty(name="Active Weapon", default=0, update=_on_active_index,
                              description="Click a weapon to show it and play its action")
    active_uid: StringProperty(name="Active Weapon Asset")
    show_all: BoolProperty(name="Everything Shown", default=False,
                           description="Every weapon and attachment is shown (Unhide All)")
    show_sockets: BoolProperty(name="Show Sockets", default=False, update=_on_show_sockets,
                               description="Show the weapons' sockets (Muzzle, sights, grips...) as small arrows")
    control: PointerProperty(type=bpy.types.Object, name="Weapon Control")
    rig: PointerProperty(type=bpy.types.Object, name="Rig", poll=_armature_poll,
                         description="The character armature the weapons are held by")
    rig_type: StringProperty(name="Rig Type")
    hand_r: StringProperty(name="Right Hand", update=_on_bone_names,
                           description="The rig bone the weapon follows in Right Hand mode")
    hand_l: StringProperty(name="Left Hand", update=_on_bone_names,
                           description="The rig bone the weapon follows in Left Hand mode")
    root_bone: StringProperty(name="Root", update=_on_bone_names,
                              description="The rig bone the weapon follows in Free mode (moves the whole character)")
    follow: EnumProperty(name="Weapon Follows", items=FOLLOW_ITEMS, default="RIGHT", update=_on_follow)
    revision: IntProperty(default=0)
    last_import: StringProperty(name="Last Import")
    # The game view (view.py)
    camera: PointerProperty(type=bpy.types.Object, name="Camera")
    camera_rig: PointerProperty(type=bpy.types.Object, name="Camera Rig")
    previous_camera: PointerProperty(type=bpy.types.Object, name="Camera Before")
    aim: FloatProperty(name="Aim", default=0.0, min=0.0, max=1.0, subtype="FACTOR", update=_on_view, options=set(),
                       description="0: the weapon at the hip. 1: aimed in, the eye on the sights")
    fov: FloatProperty(name="FOV", default=90.0, min=5.0, max=170.0, soft_max=130.0, step=100, precision=1,
                       update=_on_fov, options=set(),
                       description="Horizontal field of view at the hip, in degrees (what Unreal calls Field of View)")
    fov_set: BoolProperty(default=False)
    hip_set: BoolProperty(default=False)
    hip_matrix: FloatVectorProperty(size=16)
    hip_from: StringProperty()
    hip_space: StringProperty()
    sight_in_use: StringProperty()
    show_dot: BoolProperty(name="Red Dot at the Center", default=True, update=_on_dot, options=set(),
                           description="A red dot in the middle of the game view, where shots go (never rendered)")
    scope_picture: BoolProperty(
        name="Scope Picture", default=False, update=_on_dot, options=set(),
        description="Aimed in through a tube scope: black around a round picture with a cross, as a game draws a scope. For weapons with such a scope on")
    # Send to Unreal / Unity (sender.py)
    send_name: StringProperty(name="Name", default="",
                              description="The name of the Blueprint (Unreal) or prefab (Unity). Sending the same name again updates it")
    send_folder: StringProperty(name="Folder", default="/Game/TriaxisArmory",
                                description="The Content Browser folder the Blueprint and its assets go into")
    send_folder_unity: StringProperty(name="Folder", default="Assets/TriaxisArmory",
                                      description="The Project window folder the prefab and its assets go into")
    send_target: StringProperty(name="Project")
    send_view: EnumProperty(name="View", default="AUTO", items=(
        ("AUTO", "Automatic", "Arms only: first person. A whole body: full body"),
        ("FIRST_PERSON", "First Person", "The camera holds the arms and the weapon: only the player sees them"),
        ("FULL_BODY", "Full Body", "The body stands in the character, holds the weapon, and the camera is at its eyes")))
    send_weapons: EnumProperty(name="Weapons", default="SHOWN", items=(
        ("SHOWN", "Shown", "The weapon that is shown now, with its attachments"),
        ("ALL", "All", "Every weapon in this file, each with its own attachments. The Blueprint or prefab shows one at a time")))
    send_actions: EnumProperty(name="Animations", default="ALL", items=(
        ("SHOWN", "Shown", "Only the action that plays now"),
        ("ALL", "All", "Every action made for the weapon (Idle, Reload, Fire...), each as its own animation")))


CLASSES = (TA_Socket, TA_Aim, TA_Weapon, TA_Attachment, TA_State)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    bpy.types.Scene.triaxis_armory = PointerProperty(type=TA_State)
    bpy.types.Object.ta_enabled = BoolProperty(
        name="Shown", default=True, update=_on_enabled,
        description="Show this attachment on its weapon (hidden ones stay in the file)")


def unregister():
    del bpy.types.Object.ta_enabled
    del bpy.types.Scene.triaxis_armory
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)


def get(scene):
    return scene.triaxis_armory


def find_weapon(state, uid):
    for index, weapon in enumerate(state.weapons):
        if weapon.uid == uid:
            return index, weapon
    return -1, None


def find_attachment(state, uid):
    for index, attachment in enumerate(state.attachments):
        if attachment.uid == uid:
            return index, attachment
    return -1, None


def bump(state):
    state.revision = (state.revision + 1) % 1000000000
