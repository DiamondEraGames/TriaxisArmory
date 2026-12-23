# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Checks a .blend TriaxisArmory imported into and writes a JSON report (Unreal's TriaxisArmory.Blender test reads it).

    blender -b --factory-startup <file.blend> --python triaxis_armory_selftest.py -- --report <report.json>

Report: weapons (name, bones, vertices, materials with images, forward), attachments by kind, copies per weapon,
actions without keyframes, the visibility rules (one weapon shown; a switch through its action; Unhide All), and every
attachment copy outside its weapon's box on the side its kind belongs to.
"""

import json
import os
import sys
import traceback

import bpy  # type: ignore

HERE = os.path.dirname(os.path.abspath(__file__))
if HERE not in sys.path:
    sys.path.insert(0, HERE)


def _args():
    args = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else []
    return args[args.index("--report") + 1] if "--report" in args else os.path.join(HERE, "selftest_report.json")


def _visible(obj, layer):
    return not obj.hide_get(view_layer=layer) and not obj.hide_render


def _keys(action):
    if action is None:
        return 0
    count = 0
    for layer in getattr(action, "layers", []):
        for strip in layer.strips:
            for bag in getattr(strip, "channelbags", []):
                count += sum(len(c.keyframe_points) for c in bag.fcurves)
    if not hasattr(action, "layers"):
        count = sum(len(c.keyframe_points) for c in action.fcurves)
    return count


def main():
    import triaxis_armory as ta
    from triaxis_armory import armory, common, layout, state
    from mathutils import Vector  # type: ignore
    import numpy as np
    ta.register()
    scene = bpy.context.scene
    layer = scene.view_layers[0]
    st = state.get(scene)
    report = {"blender": bpy.app.version_string, "file": bpy.data.filepath, "weapons": [], "attachments": [],
              "problems": []}

    def problem(text):
        report["problems"].append(text)

    def world_points(obj):
        depsgraph = bpy.context.evaluated_depsgraph_get()
        ev = obj.evaluated_get(depsgraph)
        mesh = ev.to_mesh()
        co = np.empty(len(mesh.vertices) * 3, np.float32)
        mesh.vertices.foreach_get("co", co)
        mw = np.array(ev.matrix_world)
        ev.to_mesh_clear()
        pts = co.reshape(-1, 3)
        return pts @ mw[:3, :3].T + mw[:3, 3]

    for weapon in st.weapons:
        mesh = weapon.mesh.data if weapon.mesh is not None else None
        materials = []
        for material in (mesh.materials if mesh is not None else []):
            images = []
            if material is not None and material.node_tree is not None:
                images = sorted(n.label or n.name for n in material.node_tree.nodes
                                if n.type == "TEX_IMAGE" and n.image is not None
                                and os.path.isfile(bpy.path.abspath(n.image.filepath)))
            materials.append({"name": material.name if material else "", "images": images})
        used = set()
        if mesh is not None and len(mesh.polygons):
            slots = np.empty(len(mesh.polygons), np.int32)
            mesh.polygons.foreach_get("material_index", slots)
            used = set(int(x) for x in np.unique(slots))
        entry = {
            "name": weapon.name, "uid": weapon.uid, "skeletal": weapon.skeletal,
            "slots_used": len(used),
            "bones": len(weapon.root.data.bones) if weapon.root is not None and weapon.root.type == "ARMATURE" else 0,
            "vertices": len(mesh.vertices) if mesh is not None else 0,
            "materials": materials,
            "forward": list(weapon.forward), "forward_from": weapon.root.get("ta_forward_from", "") if weapon.root else "",
            "copies": len(armory.attachment_copies(scene, weapon_uid=weapon.uid)),
            "action": weapon.action.name if weapon.action else "", "action_keys": _keys(weapon.action),
            "parts": len([o for o in weapon.root.children if o.get(common.P_ROLE) == "weapon_part"]) if weapon.root else 0,
            "sockets": sorted(o.get("ta_socket", "") for o in armory.armory_objects(scene)
                              if o.get(common.P_ROLE) == "socket" and o.get(common.P_WEAPON) == weapon.uid),
            "at_origin": weapon.root is not None and weapon.root.matrix_world.translation.length < 1e-6,
        }
        report["weapons"].append(entry)
        if entry["action_keys"]:
            problem("{}: its action has {} keyframes".format(weapon.name, entry["action_keys"]))
        if not entry["at_origin"] and st.rig is None:
            problem("{}: not at the origin".format(weapon.name))
    for attachment in st.attachments:
        report["attachments"].append({"name": attachment.name, "uid": attachment.uid, "category": attachment.category,
                                      "vertices": len(attachment.mesh.vertices) if attachment.mesh else 0})

    # Visibility: exactly the active weapon; every other weapon through its own action; Unhide All.
    shown = [w.name for w in st.weapons if w.root is not None and _visible(w.root, layer)]
    report["shown"] = shown
    if len(st.weapons) and len(shown) != 1:
        problem("{} weapons shown, expected 1: {}".format(len(shown), shown))
    for weapon in st.weapons:
        armory.assign_action(armory.action_holder(scene), weapon.action)
        armory.check_actions(scene)
        if not _visible(weapon.root, layer) or any(_visible(w.root, layer) for w in st.weapons if w != weapon):
            problem("picking {}'s action did not show it alone".format(weapon.name))
        # Each copy outside the weapon, on its kind's side.
        if weapon.mesh is None:
            continue
        pts = world_points(weapon.mesh)
        f, u, r = layout.frame(Vector(weapon.forward), Vector(weapon.up))
        basis = np.array([f, u, r])
        wc = pts @ basis.T
        wlo, whi = wc.min(axis=0), wc.max(axis=0)
        for copy in armory.attachment_copies(scene, weapon_uid=weapon.uid):
            if not _visible(copy, layer):
                problem("{}: hidden while its weapon is shown".format(copy.name))
            cc = world_points(copy) @ basis.T
            clo, chi = cc.min(axis=0), cc.max(axis=0)
            kind = copy.get(common.P_CATEGORY)
            side_ok = {
                "scopes": clo[1] > whi[1],
                "muzzles": clo[0] > whi[0] - 0.05 * (whi[0] - wlo[0]),
                "underbarrels": chi[1] < wlo[1],
                "grips": chi[1] < wlo[1],
                "stocks": chi[0] < wlo[0],
                "lasers_lights": clo[2] > whi[2],
                "other": chi[2] < wlo[2],
            }.get(kind, True)
            if not side_ok:
                problem("{} ({}) is not on its side of {}".format(copy.name, kind, weapon.name))
    armory.set_show_all(scene, True)
    hidden = [o.name for o in armory.armory_objects(scene)
              if o.get(common.P_ROLE) in ("weapon", "weapon_mesh", "attachment") and not _visible(o, layer)]
    if hidden:
        problem("Unhide All left {} hidden".format(len(hidden)))
    armory.set_show_all(scene, False)
    report["copies_total"] = len(armory.attachment_copies(scene))
    report["textured_materials"] = sum(1 for w in report["weapons"] for m in w["materials"] if m["images"])
    return report


path = _args()
try:
    result = main()
except Exception:  # noqa: BLE001
    result = {"problems": ["self test raised: " + traceback.format_exc()]}
with open(path, "w", encoding="utf-8") as handle:
    json.dump(result, handle, indent=1)
print("TRIAXIS SELFTEST {} problem(s)".format(len(result.get("problems", []))))
sys.stdout.flush()
