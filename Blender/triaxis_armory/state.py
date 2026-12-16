"""TriaxisArmory's data in the .blend: Scene.triaxis_armory (weapons, attachment library, rig settings) and the
per-object attachment toggle Object.ta_enabled."""

import bpy  # type: ignore
from bpy.props import (BoolProperty, CollectionProperty, EnumProperty, FloatVectorProperty,  # type: ignore
                       IntProperty, PointerProperty, StringProperty)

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


def _on_enabled(self, context):
    from . import armory
    scene = context.scene if context is not None else None
    if scene is not None:
        armory.refresh_visibility(scene)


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


class TA_Attachment(bpy.types.PropertyGroup):
    """One attachment of the library: every weapon gets its own copy (sharing this mesh)."""
    uid: StringProperty(name="Source Asset", description="The Unreal or Unity asset this attachment came from")
    asset_name: StringProperty(name="Asset Name")
    category: StringProperty(name="Kind")
    mesh: PointerProperty(type=bpy.types.Mesh, name="Mesh")
    armature: PointerProperty(type=bpy.types.Armature, name="Armature")
    forward: FloatVectorProperty(name="Forward", size=3, default=(1.0, 0.0, 0.0))
    up: FloatVectorProperty(name="Up", size=3, default=(0.0, 0.0, 1.0))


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


CLASSES = (TA_Weapon, TA_Attachment, TA_State)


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
