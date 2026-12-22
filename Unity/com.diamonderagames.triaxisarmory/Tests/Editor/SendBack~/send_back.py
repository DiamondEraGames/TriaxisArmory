"""The Blender half of the Send to Unity test (TriaxisArmorySendTests.cs starts it, without a window):

    blender -b --factory-startup <weapons.blend> --python send_back.py -- --addon <Blender~> --out <expected.json>

The file holds the test's weapons and attachments, exported from Unity just before. This gives them a character, puts
attachments on the rifle, keys a reload and sends to the one open Unity project, as a user would. What the camera saw is
written down next to it as plain points: x right, y up, z ahead of the camera, in metres. The Unity half looks for the
same points through the prefab's own camera. Nothing here uses the add-on's own export math.
"""

import json
import math
import os
import sys

import bpy  # type: ignore
from mathutils import Matrix, Vector  # type: ignore

ARGS = sys.argv[sys.argv.index("--") + 1:]
sys.path.insert(0, ARGS[ARGS.index("--addon") + 1])
sys.dont_write_bytecode = True
import triaxis_armory as ta  # noqa: E402
from triaxis_armory import armory, common, rig, sender, state, view  # noqa: E402

SIDES = ("Right", "Left")
FINGERS = ("Index", "Middle", "Ring", "Little")


def update():
    bpy.context.view_layer.update()


def make_character(name, legs):
    """Arms (or a whole body) with the names a Unity Humanoid has, looking along -Y, a thin box around every bone."""
    data = bpy.data.armatures.new(name)
    obj = bpy.data.objects.new(name, data)
    bpy.context.scene.collection.objects.link(obj)
    bpy.context.view_layer.objects.active = obj
    bpy.ops.object.mode_set(mode="EDIT")

    def bone(bone_name, head, tail, parent=None, roll=0.0):
        made = data.edit_bones.new(bone_name)
        made.head, made.tail, made.roll = head, tail, roll
        made.parent = data.edit_bones.get(parent) if parent else None
        return bone_name
    hips = bone("Hips", (0, 0, 0.95), (0, 0, 1.1))
    chest = bone("Chest", (0, 0, 1.2), (0, 0, 1.45), hips, 0.3)
    neck = bone("Neck", (0, 0, 1.45), (0, 0, 1.55), chest)
    bone("Head", (0, 0, 1.55), (0, 0, 1.75), neck)
    for side, s in zip(SIDES, (-1.0, 1.0)):
        upper = bone(side + "UpperArm", (s * 0.18, 0, 1.42), (s * 0.20, -0.22, 1.32), chest, 0.4 * s)
        lower = bone(side + "LowerArm", (s * 0.20, -0.22, 1.32), (s * 0.12, -0.46, 1.36), upper, -0.7)
        hand = bone(side + "Hand", (s * 0.12, -0.46, 1.36), (s * 0.11, -0.55, 1.36), lower, 1.1)
        for index, finger in enumerate(FINGERS):
            z = 1.385 - 0.02 * index
            first = bone(side + finger + "Proximal", (s * 0.11, -0.55, z), (s * 0.10, -0.59, z), hand)
            bone(side + finger + "Intermediate", (s * 0.10, -0.59, z), (s * 0.09, -0.62, z), first)
        if legs:
            thigh = bone(side + "UpperLeg", (s * 0.1, 0, 0.95), (s * 0.1, 0, 0.5), hips)
            bone(side + "LowerLeg", (s * 0.1, 0, 0.5), (s * 0.1, 0, 0.05), thigh)
    bpy.ops.object.mode_set(mode="OBJECT")

    verts, faces, groups = [], [], {}
    for b in data.bones:
        r = max(0.004, min(0.05, b.length * 0.2))
        first = len(verts)
        for along in (0.05, 0.95):
            for x, z in ((-r, -r), (r, -r), (r, r), (-r, r)):
                verts.append(b.matrix_local @ Vector((x, along * b.length, z)))
        faces += [tuple(first + i for i in f) for f in ((0, 3, 2, 1), (4, 5, 6, 7), (0, 1, 5, 4), (1, 2, 6, 5), (2, 3, 7, 6),
                                                        (3, 0, 4, 7))]
        groups[b.name] = range(first, first + 8)
    mesh = bpy.data.meshes.new(name + "Mesh")
    mesh.from_pydata(verts, [], faces)
    uv = mesh.uv_layers.new(name="UVMap")
    for loop in mesh.loops:
        co = mesh.vertices[loop.vertex_index].co
        uv.data[loop.index].uv = (co.x, co.z)
    body = bpy.data.objects.new(name + "Mesh", mesh)
    bpy.context.scene.collection.objects.link(body)
    body.parent = obj
    for bone_name, indices in groups.items():
        body.vertex_groups.new(name=bone_name).add(list(indices), 1.0, "REPLACE")
    material = bpy.data.materials.new("Sleeve")
    material.use_nodes = True
    shader = next(n for n in material.node_tree.nodes if n.type == "BSDF_PRINCIPLED")
    image = bpy.data.images.new("SleeveColor", 32, 32)
    image.pixels = [v for i in range(32 * 32) for v in ((0.8, 0.2, 0.1, 1.0) if (i // 4 + i // 128) % 2 else (0.1, 0.1, 0.1, 1.0))]
    image.pack()
    node = material.node_tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    material.node_tree.links.new(node.outputs["Color"], shader.inputs["Base Color"])
    shader.inputs["Roughness"].default_value = 0.75
    mesh.materials.append(material)
    body.modifiers.new("Armature", "ARMATURE").object = obj
    update()
    return obj, body


def weapon_named(st, name):
    return next(w for w in st.weapons if w.name == name)


def copy_of(scene, st, uid, name):
    return next(o for o in armory.attachment_copies(scene, weapon_uid=uid)
                if next(a.name for a in st.attachments if a.uid == o[common.P_ATTACH]).startswith(name))


def key(owner, path, frame, value):
    setattr(owner, path, value)
    owner.keyframe_insert(path, frame=frame)


def camera_of(scene):
    update()
    loc, rot, _scale = scene.triaxis_armory.camera.matrix_world.decompose()
    return Matrix.LocRotScale(loc, rot, None)


def seen(camera, point):
    p = camera.inverted() @ Vector(point)
    return [p.x, p.y, -p.z]


def three(camera, matrix):
    """Where an object is and how it is turned: its origin, 10 cm along its front (-Y) and 10 cm up."""
    return [seen(camera, matrix @ Vector(p)) for p in ((0, 0, 0), (0, -0.1, 0), (0, 0, 0.1))]


def measure(scene, character, body, weapon, attachments):
    camera = camera_of(scene)
    graph = bpy.context.evaluated_depsgraph_get()
    root = weapon.root.evaluated_get(graph)
    first = next(b for b in root.pose.bones if b.parent is None)
    moved = root.matrix_world @ first.matrix @ root.data.bones[first.name].matrix_local.inverted()
    seen_now = {"weapon": three(camera, moved), "attachments": {}, "corners": {}}
    if "Magazine" in root.pose.bones:
        seen_now["Magazine"] = seen(camera, root.matrix_world @ root.pose.bones["Magazine"].head)
    if character is not None:
        posed = character.evaluated_get(graph)
        seen_now["hand"] = seen(camera, posed.matrix_world @ posed.pose.bones["RightHand"].head)
        seen_now["finger"] = seen(camera, posed.matrix_world @ posed.pose.bones["RightIndexIntermediate"].head)
        shape = body.evaluated_get(graph)
        seen_now["mesh"] = [seen(camera, shape.matrix_world @ v.co) for v in shape.data.vertices]
    for obj in attachments:
        place = obj.evaluated_get(graph).matrix_world
        seen_now["attachments"][obj.name] = three(camera, place)
        seen_now["corners"][obj.name] = [seen(camera, place @ v.co) for v in obj.data.vertices]
    return seen_now


def vertical_fov(scene):
    camera = scene.triaxis_armory.camera
    return math.degrees(2.0 * math.atan(math.tan(camera.data.angle_x * 0.5) * scene.render.resolution_y / scene.render.resolution_x))


def write_down(scene, name, character, body, attachments, frames):
    """Everything the camera sees at the hip on these frames, and aimed in on the first."""
    st = scene.triaxis_armory
    weapon = state.find_weapon(st, st.active_uid)[1]
    view.enable(scene)
    st.aim = 0.0
    scene.frame_set(frames[0])
    view.refresh(scene)
    result = {"name": name, "weapon": weapon.name, "fov": vertical_fov(scene), "height": camera_of(scene).translation.z,
              "action": armory.current_action(armory.action_holder(scene)).name, "fps": scene.render.fps, "frames": []}
    for frame in frames:
        scene.frame_set(frame)
        result["frames"].append(dict(measure(scene, character, body, weapon, attachments), frame=frame - frames[0]))
    scene.frame_set(frames[0])
    st.aim = 1.0
    view.refresh(scene)
    result["aimed"] = measure(scene, character, body, weapon, attachments)
    result["aimed_fov"] = vertical_fov(scene)
    st.aim = 0.0
    view.refresh(scene)
    return result


def send(scene):
    """What the button does. The one open Unity project is the test's."""
    st = scene.triaxis_armory
    assert sender.engine(st).name == "Unity", "a weapon from Unity goes to Unity"
    sender.projects(sender.engine(st), refresh=True)
    entry = sender.pick(st)
    assert entry is not None, "the open Unity project was not found"
    request, messages = sender.send(scene, entry)
    return {"id": request, "messages": messages, "project": sender.label_of(entry)}


def main():
    ta.register()
    scene = bpy.context.scene
    scene.render.resolution_x, scene.render.resolution_y = 1920, 1080
    scene.render.fps = 30
    st = state.get(scene)
    rifle, pistol = weapon_named(st, "Rifle_Test"), weapon_named(st, "Pistol_Test")
    rifle_uid, pistol_uid = rifle.uid, pistol.uid
    out = {"sends": []}

    # 1. First person arms, both weapons, a reload that moves the hand, the weapon in it, its magazine and the whole weapon
    armory.activate_weapon(scene, rifle_uid)
    arms, arms_mesh = make_character("TestArms", False)
    ok, message = rig.assign(scene, arms)
    assert ok, message
    update()
    scope, grip = copy_of(scene, st, rifle_uid, "Scopes"), copy_of(scene, st, rifle_uid, "Grips")
    laser = copy_of(scene, st, rifle_uid, "LasersLights")
    root = weapon_named(st, "Rifle_Test").root
    scope.matrix_world = root.matrix_world @ Matrix.Translation((0.0, -0.05, 0.09))
    grip.matrix_world = root.matrix_world @ Matrix.Translation((0.01, -0.3, -0.06)) @ Matrix.Rotation(0.5, 4, "X") @ Matrix.Rotation(0.3, 4, "Z")
    laser.matrix_world = root.matrix_world @ Matrix.Translation((-0.04, -0.3, 0.0))
    laser.ta_enabled = False                                # switched off: it must not come
    update()
    holder = armory.action_holder(scene)
    idle = armory.current_action(holder)
    reload_action = idle.copy()
    reload_action.name = "Rifle_Test_Reload"
    armory.assign_action(holder, reload_action)
    armory.sync_actions(scene)
    hand = arms.pose.bones["RightHand"]
    hand.rotation_mode = "XYZ"
    control = st.control.pose.bones[common.CONTROL_BONE]
    magazine = root.pose.bones["Magazine"]
    whole = next(b for b in root.pose.bones if b.parent is None)
    whole.rotation_mode = "XYZ"
    for frame, value in ((1, 0.0), (11, 1.0), (21, 0.3)):
        key(hand, "location", frame, (0.02 * value, 0.05 * value, -0.03 * value))
        key(hand, "rotation_euler", frame, (0.4 * value, -0.2 * value, 0.9 * value))
        key(control, "location", frame, (0.0, 0.02 * value, 0.01 * value))
        key(magazine, "location", frame, (0.0, 0.01 * value, -0.12 * value))
        key(whole, "rotation_euler", frame, (0.0, 0.15 * value, 0.1 * value))
        key(whole, "location", frame, (0.0, -0.03 * value, 0.0))
    scene.frame_set(1)
    st.send_name, st.send_folder_unity = "Test Arms", "TriaxisArmoryTest/Sent"
    st.send_weapons, st.send_actions = "ALL", "ALL"
    out["sends"].append(dict(write_down(scene, "arms", arms, arms_mesh, [scope, grip], (1, 6, 11, 21)), **send(scene)))

    # 2. The same again: the grip moved, the laser on, the scope off, only the rifle
    grip.matrix_world = root.matrix_world @ Matrix.Translation((0.0, -0.25, -0.06))
    laser.ta_enabled, scope.ta_enabled = True, False
    st.send_weapons = "SHOWN"
    update()
    out["sends"].append(dict(write_down(scene, "again", arms, arms_mesh, [grip, laser], (1, 11)), **send(scene)))

    # 3. A whole body
    rig.remove(scene)
    laser.ta_enabled, scope.ta_enabled = False, True
    bpy.data.objects.remove(arms_mesh)
    bpy.data.objects.remove(arms)
    armory.assign_action(armory.action_holder(scene), idle)
    armory.sync_actions(scene)
    scene.frame_set(1)
    body, body_mesh = make_character("TestBody", True)
    ok, message = rig.assign(scene, body)
    assert ok, message
    update()
    st.send_name = "TestBody"
    out["sends"].append(dict(write_down(scene, "body", body, body_mesh, [scope, grip], (1,)), **send(scene)))

    # 4. No character: the pistol alone
    rig.remove(scene)
    bpy.data.objects.remove(body_mesh)
    bpy.data.objects.remove(body)
    armory.activate_weapon(scene, pistol_uid)
    st.send_name = ""
    out["sends"].append(dict(write_down(scene, "alone", None, None, [], (1,)), **send(scene)))
    with open(ARGS[ARGS.index("--out") + 1], "w", encoding="utf-8") as handle:
        json.dump(out, handle, indent=1)


main()
