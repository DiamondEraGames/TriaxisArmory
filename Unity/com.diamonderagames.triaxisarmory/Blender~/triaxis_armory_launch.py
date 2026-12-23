# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Started by Unreal's TriaxisArmory:

    blender [file.blend] --python triaxis_armory_launch.py -- --ta-request <Requests/<id>.json> [--ta-quit]

Loads the triaxis_armory package next to this file for this Blender (no install needed) and imports the request.
When this Blender already has TriaxisArmory installed and switched on, that copy is used, unless the one next to this
file is newer (then this one replaces it for this session and the panel offers to update the installed copy).
"""

import importlib
import os
import re
import sys
import types

import bpy  # type: ignore

HERE = os.path.dirname(os.path.abspath(__file__))


def _version_of_folder(folder):
    try:
        with open(os.path.join(folder, "triaxis_armory", "common.py"), encoding="utf-8") as handle:
            match = re.search(r"ADDON_VERSION\s*=\s*\((\d+),\s*(\d+),\s*(\d+)\)", handle.read())
        return tuple(int(x) for x in match.groups()) if match else (0, 0, 0)
    except OSError:
        return (0, 0, 0)


def _loaded_copy():
    """An installed TriaxisArmory Blender already loaded (as an add-on or an extension), else None."""
    for name, module in list(sys.modules.items()):
        if not isinstance(module, types.ModuleType) or not (name == "triaxis_armory" or name.endswith(".triaxis_armory")):
            continue
        if module.__dict__.get("TRIAXIS_ARMORY") is True and callable(module.__dict__.get("launch")):
            return module
    return None


def main():
    mine = _version_of_folder(HERE)
    module = _loaded_copy()
    if module is not None:
        theirs = tuple(getattr(module.common, "ADDON_VERSION", (0, 0, 0)))
        if theirs >= mine:
            module.launch(sys.argv)
            return
        print("[TriaxisArmory] the installed copy {} is older than the engine's {}: using the engine's for this session"
              .format(".".join(map(str, theirs)), ".".join(map(str, mine))))
        try:
            module.unregister()
        except Exception:  # noqa: BLE001
            pass
        for name in [n for n in sys.modules if n == module.__name__ or n.startswith(module.__name__ + ".")]:
            del sys.modules[name]
    if HERE not in sys.path:
        sys.path.insert(0, HERE)
    package = importlib.import_module("triaxis_armory")
    package.launch(sys.argv)


main()
