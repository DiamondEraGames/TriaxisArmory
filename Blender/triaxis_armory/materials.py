# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Blender materials from the Unreal materials of an export (manifest "materials" entries).

Unreal says which texture is which (base color, normal, roughness, metallic, packed occlusion-roughness-metallic,
emissive); each becomes an image node into a Principled BSDF. Unreal normal maps are DirectX style (green down), so the
green channel is flipped for Blender (OpenGL style) unless Unreal already flips it on import (the texture's own Flip Green
Channel). One Blender material per Unreal material, shared by every mesh that uses it.

The images are copied next to the .blend (<blend name>_textures) and linked with relative paths, so the file keeps
working after the export folder is cleaned up.
"""

import colorsys
import filecmp
import json
import os
import shutil
import zlib

import bpy  # type: ignore

from . import common


def _color_for(key):
    hue = (zlib.crc32(key.encode("utf-8")) % 360) / 360.0
    r, g, b = colorsys.hsv_to_rgb(hue, 0.25, 0.6)
    return (r, g, b, 1.0)


def texture_folder():
    """Where images go: <folder of the .blend>/<blend name>_textures (the .blend is saved before importing)."""
    blend = bpy.data.filepath
    if not blend:
        return None
    stem = os.path.splitext(os.path.basename(blend))[0]
    return os.path.join(os.path.dirname(blend), stem + "_textures")


MISSING_KEY = "__missing_textures__"   # in the request's material cache: messages about textures that were not there


def load_image(export_dir, relative, non_color):
    """The image of an exported texture, copied into the .blend's texture folder (reused when already loaded with the
    same colour space: a texture used as a colour and as a mask gets one image each)."""
    source = os.path.join(export_dir, relative)
    if not os.path.isfile(source):
        return None
    folder = texture_folder()
    target = source
    if folder:
        os.makedirs(folder, exist_ok=True)
        target = os.path.join(folder, os.path.basename(source))
        try:
            same = os.path.isfile(target) and filecmp.cmp(target, source, shallow=False)
        except OSError:
            same = False
        if not same:
            temp = target + ".tmp"
            shutil.copyfile(source, temp)
            os.replace(temp, target)
    wanted = "Non-Color" if non_color else "sRGB"
    image = None
    for existing in bpy.data.images:
        if existing.filepath and common.norm_path(bpy.path.abspath(existing.filepath)) == common.norm_path(target) \
                and existing.colorspace_settings.name == wanted:
            image = existing
            image.reload()
            break
    if image is None:
        image = bpy.data.images.load(target, check_existing=False)
        stem = os.path.splitext(os.path.basename(target))[0]
        image.name = stem + (" (Non-Color)" if non_color else "")
    if folder:
        try:
            image.filepath = bpy.path.relpath(target)
        except ValueError:
            image.filepath = target  # another drive: keep the absolute path
    try:
        image.colorspace_settings.name = "Non-Color" if non_color else "sRGB"
    except TypeError:
        pass
    image.alpha_mode = "CHANNEL_PACKED" if non_color else "STRAIGHT"
    return image


def _image_node(tree, image, x, y, label):
    node = tree.nodes.new("ShaderNodeTexImage")
    node.image = image
    node.label = label
    node.location = (x, y)
    return node


def _separate(tree, x, y):
    try:
        node = tree.nodes.new("ShaderNodeSeparateColor")
    except RuntimeError:
        node = tree.nodes.new("ShaderNodeSeparateRGB")
    node.location = (x, y)
    return node


def _combine(tree, x, y):
    try:
        node = tree.nodes.new("ShaderNodeCombineColor")
    except RuntimeError:
        node = tree.nodes.new("ShaderNodeCombineRGB")
    node.location = (x, y)
    return node


def _input(node, *names):
    for name in names:
        socket = node.inputs.get(name)
        if socket is not None:
            return socket
    return None


def build_material(entry, export_dir, cache):
    """The Blender material of one Unreal material slot entry (shared by Unreal material path)."""
    path = entry.get("material") or ""
    key = path or ("slot:" + entry.get("slot", ""))
    if key in cache:
        return cache[key]
    material = None
    if path:
        material = next((m for m in bpy.data.materials if m.get(common.P_UE_MATERIAL) == path), None)
    name = entry.get("material_name") or entry.get("slot") or "Material"
    if material is None:
        material = bpy.data.materials.new(name)
        material[common.P_UE_MATERIAL] = path
    signature = json.dumps(entry, sort_keys=True, default=str)
    if material.get("ta_entry") != signature or material.node_tree is None or not len(material.node_tree.nodes):
        _fill(material, entry, export_dir, key, cache)   # changed in Unreal (or new): rebuilt
        material["ta_entry"] = signature
    # unchanged in Unreal: the material keeps whatever was done to it in Blender
    cache[key] = material
    return material


def _fill(material, entry, export_dir, key, cache=None):
    textures = entry.get("textures", {}) or {}
    base_value = entry.get("base_color_value")
    tint = entry.get("base_color_tint")
    color = tuple(base_value[:4]) if base_value and len(base_value) >= 3 else _color_for(key)
    if len(color) == 3:
        color = color + (1.0,)
    material.diffuse_color = color
    if hasattr(material, "use_nodes") and not material.use_nodes:
        material.use_nodes = True
    tree = material.node_tree
    if tree is None:
        return
    tree.nodes.clear()
    output = tree.nodes.new("ShaderNodeOutputMaterial")
    output.location = (400, 0)
    bsdf = tree.nodes.new("ShaderNodeBsdfPrincipled")
    bsdf.location = (0, 0)
    tree.links.new(bsdf.outputs[0], output.inputs["Surface"])
    base_input = _input(bsdf, "Base Color")
    base_input.default_value = color

    def image(kind, non_color):
        relative = textures.get(kind)
        if not relative:
            return None
        found = load_image(export_dir, relative, non_color)
        if found is None and cache is not None:
            cache.setdefault(MISSING_KEY, []).append("{}: {} texture missing ({})".format(
                material.name, kind.replace("_", " "), os.path.join(export_dir, relative)))
        return found

    y = 300
    base = image("base_color", False)
    if base is not None:
        node = _image_node(tree, base, -700, y, "Base Color")
        out = node.outputs["Color"]
        if tint and len(tint) >= 3 and any(abs(float(v) - 1.0) > 1e-3 for v in tint[:3]):
            mix = tree.nodes.new("ShaderNodeMix") if hasattr(bpy.types, "ShaderNodeMix") else None
            if mix is not None:
                mix.data_type = "RGBA"
                mix.blend_type = "MULTIPLY"
                mix.location = (-300, y)
                mix.inputs["Factor"].default_value = 1.0
                tree.links.new(out, mix.inputs[6])
                mix.inputs[7].default_value = (float(tint[0]), float(tint[1]), float(tint[2]), 1.0)
                out = mix.outputs[2]
        tree.links.new(out, base_input)
        if entry.get("blend_mode") in ("masked", "translucent"):
            alpha = _input(bsdf, "Alpha")
            if alpha is not None:
                tree.links.new(node.outputs["Alpha"], alpha)
        y -= 300

    def smooth_to_rough(socket, x, y_at):
        """Unity's smoothness is 1 - roughness."""
        invert = tree.nodes.new("ShaderNodeMath")
        invert.operation = "SUBTRACT"
        invert.inputs[0].default_value = 1.0
        invert.location = (x, y_at)
        invert.label = "Smoothness to Roughness"
        tree.links.new(socket, invert.inputs[1])
        return invert.outputs[0]

    orm = image("orm", True)
    # Unity's packed maps: metallic in red, smoothness in alpha (Built-in/URP Metallic, HDRP Mask Map); the specular
    # setup's smoothness in alpha only; a plain smoothness map.
    packed = next(((kind, image(kind, True)) for kind in ("mask_map", "metallic_smoothness", "smoothness_alpha")
                   if textures.get(kind)), (None, None))
    smoothness = image("smoothness", True) if textures.get("smoothness") else None
    if orm is not None:
        node = _image_node(tree, orm, -900, y, "Occlusion Roughness Metallic")
        split = _separate(tree, -500, y)
        tree.links.new(node.outputs["Color"], split.inputs[0])
        tree.links.new(split.outputs[1], _input(bsdf, "Roughness"))
        tree.links.new(split.outputs[2], _input(bsdf, "Metallic"))
        y -= 300
    elif packed[1] is not None or smoothness is not None:
        kind, texture = packed
        if texture is not None:
            label = {"mask_map": "Mask Map", "metallic_smoothness": "Metallic Smoothness",
                     "smoothness_alpha": "Specular Smoothness"}[kind]
            node = _image_node(tree, texture, -1000, y, label)
            if kind != "smoothness_alpha":
                split = _separate(tree, -650, y)
                tree.links.new(node.outputs["Color"], split.inputs[0])
                tree.links.new(split.outputs[0], _input(bsdf, "Metallic"))
            elif entry.get("metallic_value") is not None:
                _input(bsdf, "Metallic").default_value = float(entry["metallic_value"])
            tree.links.new(smooth_to_rough(node.outputs["Alpha"], -400, y - 150), _input(bsdf, "Roughness"))
        else:
            node = _image_node(tree, smoothness, -1000, y, "Smoothness")
            tree.links.new(smooth_to_rough(node.outputs["Color"], -400, y - 150), _input(bsdf, "Roughness"))
            if entry.get("metallic_value") is not None:
                _input(bsdf, "Metallic").default_value = float(entry["metallic_value"])
        y -= 300
    else:
        for kind, label, socket in (("roughness", "Roughness", "Roughness"), ("metallic", "Metallic", "Metallic")):
            texture = image(kind, True)
            if texture is None:
                continue
            node = _image_node(tree, texture, -700, y, label)
            tree.links.new(node.outputs["Color"], _input(bsdf, socket))
            y -= 300
        if "roughness" not in textures and entry.get("roughness_value") is not None:
            _input(bsdf, "Roughness").default_value = float(entry["roughness_value"])
        if "metallic" not in textures and entry.get("metallic_value") is not None:
            _input(bsdf, "Metallic").default_value = float(entry["metallic_value"])

    normal = image("normal", True)
    if normal is not None:
        node = _image_node(tree, normal, -1100, y, "Normal")
        source = node.outputs["Color"]
        if entry.get("normal_flip_green", True):
            split = _separate(tree, -800, y)
            invert = tree.nodes.new("ShaderNodeMath")
            invert.operation = "SUBTRACT"
            invert.inputs[0].default_value = 1.0
            invert.location = (-600, y - 120)
            join = _combine(tree, -400, y)
            tree.links.new(source, split.inputs[0])
            tree.links.new(split.outputs[0], join.inputs[0])
            tree.links.new(split.outputs[1], invert.inputs[1])
            tree.links.new(invert.outputs[0], join.inputs[1])
            tree.links.new(split.outputs[2], join.inputs[2])
            source = join.outputs[0]
        normal_map = tree.nodes.new("ShaderNodeNormalMap")
        normal_map.location = (-200, y)
        if entry.get("normal_strength") is not None:
            normal_map.inputs["Strength"].default_value = float(entry["normal_strength"])
        tree.links.new(source, normal_map.inputs["Color"])
        tree.links.new(normal_map.outputs["Normal"], _input(bsdf, "Normal"))
        y -= 300

    # Unity: smoothness in the base color's alpha (Standard / URP "Smoothness Source: Albedo Alpha")
    if base is not None and entry.get("smoothness_from_base_alpha"):
        rough = _input(bsdf, "Roughness")
        base_node = next((n for n in tree.nodes if n.type == "TEX_IMAGE" and n.image == base), None)
        if base_node is not None and rough is not None:
            tree.links.new(smooth_to_rough(base_node.outputs["Alpha"], -400, 450), rough)

    emissive = image("emissive", False)
    emission_value = entry.get("emissive_value")
    socket = _input(bsdf, "Emission Color", "Emission")
    strength = _input(bsdf, "Emission Strength")
    if emissive is not None:
        node = _image_node(tree, emissive, -700, y, "Emissive")
        out = node.outputs["Color"]
        if emission_value and len(emission_value) >= 3 and any(abs(float(v) - 1.0) > 1e-3 for v in emission_value[:3]) \
                and hasattr(bpy.types, "ShaderNodeMix"):
            mix = tree.nodes.new("ShaderNodeMix")
            mix.data_type = "RGBA"
            mix.blend_type = "MULTIPLY"
            mix.location = (-300, y)
            mix.inputs["Factor"].default_value = 1.0
            tree.links.new(out, mix.inputs[6])
            mix.inputs[7].default_value = (float(emission_value[0]), float(emission_value[1]), float(emission_value[2]), 1.0)
            out = mix.outputs[2]
        if socket is not None:
            tree.links.new(out, socket)
        if strength is not None:
            strength.default_value = 1.0
    elif emission_value and len(emission_value) >= 3 and max(float(v) for v in emission_value[:3]) > 1e-3:
        if socket is not None:
            socket.default_value = (float(emission_value[0]), float(emission_value[1]), float(emission_value[2]), 1.0)
        if strength is not None:
            strength.default_value = 1.0

    mode = entry.get("blend_mode", "opaque")
    if mode == "translucent":
        alpha = _input(bsdf, "Alpha")
        if alpha is not None and not alpha.is_linked:
            alpha.default_value = float(entry.get("opacity_value", 0.25))
        _set_blending(material, True)
    elif mode == "masked":
        _set_blending(material, False, clip=True)


def _set_blending(material, blended, clip=False):
    if hasattr(material, "surface_render_method"):
        material.surface_render_method = "BLENDED" if blended else "DITHERED"
    elif hasattr(material, "blend_method"):
        material.blend_method = "BLEND" if blended else ("CLIP" if clip else "OPAQUE")
