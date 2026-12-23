# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""TriaxisArmory constants and small helpers shared by every module."""

import os
import re
import time

import bpy  # type: ignore

ADDON_NAME = "TriaxisArmory"
ADDON_VERSION = (1, 4, 0)
LOG_PREFIX = "[TriaxisArmory]"

# (id, label, where it goes, plural for messages). The order of Unreal's menu and of the panel.
CATEGORIES = (
    ("scopes", "Scopes", "above the weapon"),
    ("lasers_lights", "Lasers & Lights", "to the right of the weapon"),
    ("underbarrels", "Underbarrels", "under the front of the weapon"),
    ("stocks", "Stocks", "behind the weapon"),
    ("grips", "Grips", "under the back of the weapon"),
    ("muzzles", "Muzzles", "in front of the weapon"),
    ("other", "Other", "to the left of the weapon"),
)
CATEGORY_IDS = tuple(c[0] for c in CATEGORIES)
CATEGORY_LABEL = {c[0]: c[1] for c in CATEGORIES}
CATEGORY_WHERE = {c[0]: c[2] for c in CATEGORIES}

ROOT_COLLECTION = "TriaxisArmory"
WEAPONS_COLLECTION = "TA Weapons"
ATTACHMENTS_COLLECTION = "TA Attachments"
SOCKETS_COLLECTION = "TA Sockets"
CONTROLS_COLLECTION = "TA Controls"

CONTROL_OBJECT = "TA_WeaponControl"
CONTROL_BONE = "TA_Weapon"
CONTROL_WIDGET = "TA_WGT_WeaponControl"

FOLLOW_CONSTRAINTS = {
    "RIGHT": "TA Follow Right Hand",
    "LEFT": "TA Follow Left Hand",
    "FREE": "TA Follow Rig Root",
}

# Object custom properties (identity survives saves and Shift+D copies).
P_ROLE = "ta_role"            # weapon | weapon_mesh | weapon_part | attachment | attachment_mesh | socket | control
P_WEAPON = "ta_weapon"        # the weapon's uid (Unreal asset path) on its objects, its attachment copies and actions
P_ATTACH = "ta_attachment"    # the attachment's uid on its copies
P_CATEGORY = "ta_category"
P_AUTO = "ta_auto_matrix"     # an attachment copy's last automatic placement (16 floats): moved by hand when it differs
P_ASSET = "ta_asset"          # on meshes: the Unreal asset path
P_SOURCE = "ta_source_id"     # on meshes: Unreal's id of the asset's source geometry (unchanged = nothing to rebuild)
P_UE_MATERIAL = "ta_ue_material"


def log(message):
    print("{} {}".format(LOG_PREFIX, message))


def now_text():
    return time.strftime("%H:%M:%S")


P_COLLECTION = "ta_collection"   # on TriaxisArmory's collections: which one it is (a renamed one is still found)
P_LAYOUT = "ta_action_editor"    # on a scene: 1 = TriaxisArmory gave its file the Action Editor, 0 = layout kept as is


def _find_collection(name):
    for collection in bpy.data.collections:
        if collection.get(P_COLLECTION) == name and collection.library is None:
            return collection
    found = bpy.data.collections.get(name)
    return found if found is not None and found.get(P_COLLECTION) in (None, name) else None


def _in_scene(collection, scene):
    return collection == scene.collection or collection in scene.collection.children_recursive


def ensure_collection(name, parent, scene=None):
    """The collection `name` (found by its tag even when renamed; made if missing), linked under `parent` unless the
    user already put it somewhere else in the scene."""
    collection = _find_collection(name)
    if collection is None:
        collection = bpy.data.collections.new(name)
    if collection.get(P_COLLECTION) != name:
        collection[P_COLLECTION] = name
    if scene is not None and _in_scene(collection, scene):
        return collection
    if parent is not None and collection.name not in parent.children:
        try:
            parent.children.link(collection)
        except RuntimeError:
            pass
    return collection


def root_collection(scene):
    return ensure_collection(ROOT_COLLECTION, scene.collection, scene)


def weapons_collection(scene):
    return ensure_collection(WEAPONS_COLLECTION, root_collection(scene), scene)


def attachments_collection(scene):
    return ensure_collection(ATTACHMENTS_COLLECTION, root_collection(scene), scene)


def category_collection(scene, category):
    return ensure_collection("TA " + CATEGORY_LABEL.get(category, category.title()), attachments_collection(scene),
                             scene)


def sockets_collection(scene):
    return ensure_collection(SOCKETS_COLLECTION, root_collection(scene), scene)


def controls_collection(scene):
    return ensure_collection(CONTROLS_COLLECTION, root_collection(scene), scene)


def link_collections(scene):
    """Every TriaxisArmory collection that exists back in the scene (one the user unlinked or renamed too), so the
    objects in them are found before anything is made again."""
    weapons_collection(scene)
    sockets_collection(scene)
    controls_collection(scene)
    for category in CATEGORY_IDS:
        if _find_collection("TA " + CATEGORY_LABEL[category]) is not None:
            category_collection(scene, category)


def link_only(obj, collection):
    """Puts obj in `collection` only."""
    for other in list(obj.users_collection):
        if other != collection:
            other.objects.unlink(obj)
    if obj.name not in collection.objects:
        collection.objects.link(obj)


_PREFIXES = ("SKM_", "SK_", "SM_", "S_", "BP_", "SKEL_", "PF_", "PFB_", "PREFAB_")   # Unreal and Unity type prefixes


def display_name(asset_name):
    """SK_akm -> akm, SM_Attach_acog -> Attach_acog (the asset name without its type prefix)."""
    for prefix in _PREFIXES:
        if asset_name.upper().startswith(prefix) and len(asset_name) > len(prefix):
            return asset_name[len(prefix):]
    return asset_name


def attachment_name(asset_name):
    """SM_Attach_acog -> acog: an attachment's name without its type prefix and an Attach_ / ATT_ prefix."""
    name = display_name(asset_name)
    for prefix in ("Attach_", "Attachment_", "ATT_"):
        if name.lower().startswith(prefix.lower()) and len(name) > len(prefix):
            return name[len(prefix):]
    return name


def short(text, limit=60):
    return text if len(text) <= limit else text[:limit - 1] + "~"


def safe_file_name(text):
    return re.sub(r"[^A-Za-z0-9_.-]+", "_", text).strip("._") or "item"


def norm_path(path):
    if not path:
        return ""
    return os.path.normcase(os.path.normpath(os.path.abspath(path)))


def view_layer_of(scene):
    context_layer = getattr(bpy.context, "view_layer", None)
    if context_layer is not None and getattr(bpy.context, "scene", None) == scene:
        return context_layer
    return scene.view_layers[0]


def set_hidden(obj, hidden, view_layer):
    """Hides or shows obj in the viewport (the Outliner's eye) and in renders."""
    try:
        if obj.hide_get(view_layer=view_layer) != hidden:
            if hidden and obj.select_get(view_layer=view_layer):
                obj.select_set(False, view_layer=view_layer)
            obj.hide_set(hidden, view_layer=view_layer)
    except RuntimeError:
        pass  # not in this view layer (an excluded collection)
    if obj.hide_render != hidden:
        obj.hide_render = hidden


def fake_user(datablock):
    """Keeps an action (or other datablock) in the file when nothing uses it."""
    if datablock is not None and not datablock.use_fake_user:
        datablock.use_fake_user = True


def tag_redraw_all():
    wm = getattr(bpy.context, "window_manager", None)
    if wm is None:
        return
    for window in wm.windows:
        screen = window.screen
        if screen is None:
            continue
        for area in screen.areas:
            if area.type in {"VIEW_3D", "DOPESHEET_EDITOR", "OUTLINER", "PROPERTIES"}:
                area.tag_redraw()
