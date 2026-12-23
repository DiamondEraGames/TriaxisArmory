# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""TriaxisArmory for Blender: weapons and attachments from Unreal Engine 5, ready to animate on Auto-Rig Pro or
Rigify characters.

Unreal (Content Browser > right-click > TriaxisArmory) exports weapons and attachments and starts Blender with this
add-on (../triaxis_armory_launch.py), or hands the import to a Blender that already has the chosen .blend open. Nothing
has to be installed for that. Installing it (Edit > Preferences > Add-ons > Install from Disk, or the Setup panel's
Install in This Blender) lets a Blender you start yourself take imports too.

Panel: 3D View > Sidebar (N) > TriaxisArmory.
"""

bl_info = {
    "name": "TriaxisArmory",
    "author": "Diamond Era Games",
    "version": (1, 4, 0),
    "blender": (4, 4, 0),   # slotted actions: the rig, the control and the weapon share one action
    "location": "3D View > Sidebar (N) > TriaxisArmory",
    "description": "Weapons and attachments from Unreal Engine 5 and Unity: one action per weapon, attachments "
                   "sorted by kind, Assign Rig for Auto-Rig Pro, Rigify and Mixamo rigs, the player's view with aiming, "
                   "Send to Unreal as a ready Blueprint, Send to Unity as a ready prefab",
    "category": "Animation",
}

TRIAXIS_ARMORY = True   # marks this package for the launch script (whatever name Blender imported it under)

import bpy  # type: ignore

from . import (action_grid, armory, bridge, character, ckmesh, common, importer, layout, materials, rig,  # noqa: F401
               sender, sights, state, ui, view)


def is_registered():
    return hasattr(bpy.types.Scene, "triaxis_armory") and hasattr(bpy.types, "TRIAXIS_PT_main")


def register():
    if is_registered():
        return
    state.register()
    ui.register()
    action_grid.register()
    armory.register()
    view.register()
    bridge.register_handlers()
    bridge.start()


def unregister():
    if not is_registered():
        return
    bridge.stop()
    bridge.unregister_handlers()
    view.unregister()
    armory.unregister()
    action_grid.unregister()
    ui.unregister()
    state.unregister()


def version_text():
    return ".".join(map(str, common.ADDON_VERSION))


def launch(argv):
    """Entry from triaxis_armory_launch.py (Blender started by Unreal):
        --ta-request <path>   import this request file now (claimed like any other)
        --ta-quit             quit when done (background imports)
        --ta-show             a Blender with a window opening the file: open the sidebar and frame the shown weapon
    """
    args = argv[argv.index("--") + 1:] if "--" in argv else []
    request_path = None
    quit_after = False
    show = False
    for index, arg in enumerate(args):
        if arg == "--ta-request" and index + 1 < len(args):
            request_path = args[index + 1]
        elif arg == "--ta-quit":
            quit_after = True
        elif arg == "--ta-show":
            show = True
    register()
    if show and not bpy.app.background:
        def reveal_later():
            try:
                ui.reveal()
            except Exception as error:  # noqa: BLE001  (a nicety; never stop Blender over it)
                common.log("could not frame the weapon: {}".format(error))
            return None
        bpy.app.timers.register(reveal_later, first_interval=0.5)
    if not request_path:
        return None
    if bpy.app.background:
        return _run_request(request_path, quit_after)

    def later():
        _run_request(request_path, False)
        return None

    bpy.app.timers.register(later, first_interval=0.2)
    return None


def _run_request(request_path, quit_after):
    request = bridge.claim(request_path)
    if request is None:
        common.log("request {} was already taken or is unreadable".format(request_path))
        result = None
    else:
        result = bridge.process(request)
    if quit_after:
        bridge.stop()
        import sys
        sys.stdout.flush()
        if not bpy.app.background:
            bpy.ops.wm.quit_blender()
        # A background Blender (-b) quits on its own once the --python script returns.
    return result
