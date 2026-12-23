# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""Where a weapon is aimed: the line the eye looks down, from the weapon's own sights or from the scope on it.

A line is (rear point, direction, kind) in the world. In this order:
  a scope that is on the weapon   its own sockets (rear and front sight, or one Aim / Scope socket), else the opening
                                  you look through, found by shooting rays through its model, else the middle of its
                                  rear end (scopes whose lenses are closed in the model)
  the weapon's iron sights        its sockets: a rear and a front sight, or one Aim / ADS / Sight socket
  neither                         a line along the top of the weapon
"""

import numpy as np
from mathutils import Matrix, Vector  # type: ignore
from mathutils.bvhtree import BVHTree  # type: ignore

from . import armory, common, layout, state

REAR_SOCKETS = ("sight_rear", "rear_sight", "sightrear", "rearsight", "ironsight_rear", "ironsightrear", "sight_r",
                "backsight", "back_sight", "sight_back")
FRONT_SOCKETS = ("sight_front", "front_sight", "sightfront", "frontsight", "ironsight_front", "ironsightfront",
                 "sight_f")
AIM_SOCKETS = ("aim", "ads", "aimpoint", "aim_point", "aimsocket", "aim_socket", "sight", "sightsocket", "sight_socket",
               "ironsight", "iron_sight", "ironsights", "sights", "scope", "scope_aim", "eye", "eyepoint", "eye_point",
               "camera", "adscamera", "ads_camera", "aimcamera", "aim_camera")
IRONS = ""                 # the sight name of the weapon's own sights
IRONS_LABEL = "iron sights"

_OPENINGS = {}             # mesh name -> (key, opening): one look per mesh


def _norm(name):
    return name.lower().replace(" ", "_").replace("-", "_").replace(".", "_")


def _pick(points, names):
    for name in names:
        if name in points:
            return points[name]
    return None


def _line_from_points(points, forward):
    """points {socket name: position}. (rear, direction) or None."""
    rear, front = _pick(points, REAR_SOCKETS), _pick(points, FRONT_SOCKETS)
    if rear is not None and front is not None and (front - rear).length > 1e-4:
        direction = (front - rear).normalized()
        if direction.dot(forward) < 0.0:      # named the other way round
            rear, direction = front, -direction
        if direction.dot(forward) > 0.5:
            return rear, direction
    single = rear if rear is not None else _pick(points, AIM_SOCKETS)
    if single is not None:
        return single, forward.copy()
    return None


# ---------------------------------------------------------------------------------------------------------------------
# The opening of a scope
# ---------------------------------------------------------------------------------------------------------------------
def _see_through(material):
    return material is not None and (getattr(material, "surface_render_method", "") == "BLENDED"
                                     or getattr(material, "blend_method", "") == "BLEND")


def _named_glass(material):
    return material is not None and any(word in material.name.lower() for word in
                                        ("glass", "lens", "reticle", "reticule", "crosshair", "hologram"))


def _glass_slots(mesh):
    """Which material slots are glass: the see-through ones and those named so, unless that would leave no solid part."""
    materials = list(mesh.materials) or [None]
    both = [_see_through(m) or _named_glass(m) for m in materials]
    if all(both):
        both = [_see_through(m) for m in materials]
    return np.array([False] * len(materials) if all(both) else both)


def _solid_tree(mesh, glass):
    """A ray tree of the mesh without its glass."""
    count = len(mesh.polygons)
    if not count:
        return None
    mesh.calc_loop_triangles()
    tris = np.empty(len(mesh.loop_triangles) * 3, np.int32)
    mesh.loop_triangles.foreach_get("vertices", tris)
    tri_poly = np.empty(len(mesh.loop_triangles), np.int32)
    mesh.loop_triangles.foreach_get("polygon_index", tri_poly)
    slots = np.empty(count, np.int32)
    mesh.polygons.foreach_get("material_index", slots)
    keep = ~glass[np.clip(slots, 0, len(glass) - 1)][tri_poly]
    if not keep.any():
        return None
    co = np.empty(len(mesh.vertices) * 3, np.float32)
    mesh.vertices.foreach_get("co", co)
    return BVHTree.FromPolygons(co.reshape(-1, 3).tolist(), tris.reshape(-1, 3)[keep].tolist(), all_triangles=True)


def _free_grid(tree, origin, forward, right, up, reach, r_values, u_values):
    """True where a ray along forward passes the whole model."""
    free = np.zeros((len(u_values), len(r_values)), bool)
    for i, u in enumerate(u_values):
        row = origin + up * float(u)
        for j, r in enumerate(r_values):
            free[i, j] = tree.ray_cast(row + right * float(r), forward, reach)[0] is None
    return free


def _enclosed(free):
    """Labels of the free areas that no path along the grid joins to its border: [(cells, mask)], largest first."""
    outside = np.zeros_like(free)
    outside[0], outside[-1] = free[0], free[-1]
    outside[:, 0] |= free[:, 0]
    outside[:, -1] |= free[:, -1]

    def grow(mask):
        while True:
            wider = mask.copy()
            wider[1:] |= mask[:-1]
            wider[:-1] |= mask[1:]
            wider[:, 1:] |= mask[:, :-1]
            wider[:, :-1] |= mask[:, 1:]
            wider &= free
            if (wider == mask).all():
                return mask
            mask = wider

    left = free & ~grow(outside)
    areas = []
    while left.any():
        seed = np.zeros_like(free)
        first = np.argwhere(left)[0]
        seed[first[0], first[1]] = True
        area = grow(seed)
        areas.append((int(area.sum()), area))
        left &= ~area
    return sorted(areas, key=lambda a: -a[0])


def opening(mesh, forward, up):
    """Where to look through a scope or sight: {"point" (its rear end on the line), "size", "how"} in the mesh's own
    space, or None for an empty mesh. how: "opening" (a hole through the model with material all round it), "lens" (its
    rearmost glass) or "rear end"."""
    key = (len(mesh.vertices), len(mesh.polygons), tuple(round(v, 4) for v in forward), str(mesh.get(common.P_SOURCE)))
    cached = _OPENINGS.get(mesh.name)
    if cached is not None and cached[0] == key:
        return cached[1]
    result = _find_opening(mesh, forward, up)
    _OPENINGS[mesh.name] = (key, result)
    return result


def _find_opening(mesh, forward, up):
    if not len(mesh.vertices):
        return None
    f, u, r = layout.frame(forward, up)
    co = np.empty(len(mesh.vertices) * 3, np.float32)
    mesh.vertices.foreach_get("co", co)
    coords = co.reshape(-1, 3).astype(np.float64) @ np.array([f, u, r], np.float64).T
    lo, hi = coords.min(axis=0), coords.max(axis=0)
    length, height, width = (float(v) for v in hi - lo)
    glass = _glass_slots(mesh)
    tree = _solid_tree(mesh, glass)
    if tree is not None and height > 1e-4 and width > 1e-4:
        start = f * float(lo[0] - 0.01)
        reach = length + 0.02

        def look(r0, r1, u0, u1, cells):
            step = max(r1 - r0, u1 - u0) / cells
            rs = np.arange(r0 - step, r1 + step * 1.5, step)
            us = np.arange(u0 - step, u1 + step * 1.5, step)
            return rs, us, _free_grid(tree, start, f, r, u, reach, rs, us), step

        rs, us, free, step = look(float(lo[2]), float(hi[2]), float(lo[1]), float(hi[1]), 72)
        areas = _enclosed(free)
        # The window is the largest hole; a mount's screw or weight holes are small and low.
        if areas and areas[0][0] * step * step >= 1.0e-5:      # at least 10 mm2
            cells = np.argwhere(areas[0][1])
            u0, u1 = us[cells[:, 0].min()] - step, us[cells[:, 0].max()] + step
            r0, r1 = rs[cells[:, 1].min()] - step, rs[cells[:, 1].max()] + step
            rs2, us2, free2, step2 = look(r0, r1, u0, u1, 64)   # again, closer
            finer = _enclosed(free2)
            if finer:
                cells, rs, us, step = np.argwhere(finer[0][1]), rs2, us2, step2
            rr, uu = rs[cells[:, 1]], us[cells[:, 0]]
            at_r, at_u = float(rr.min() + rr.max()) * 0.5, float(uu.min() + uu.max()) * 0.5
            size = float(min(np.ptp(rr), np.ptp(uu)) + step)
            near = np.hypot(coords[:, 2] - at_r, coords[:, 1] - at_u) <= size * 0.5 + 0.012
            back = float(coords[near][:, 0].min()) if near.any() else float(lo[0])
            return {"point": f * back + u * at_u + r * at_r, "size": size, "length": length, "how": "opening"}
    # No way through the model: the rearmost lens, else the middle of the rear end (the ocular is there).
    how, rear = "rear end", coords[coords[:, 0] <= lo[0] + max(0.04 * length, 0.004)]
    if glass.any() and len(mesh.polygons):
        slots = np.empty(len(mesh.polygons), np.int32)
        mesh.polygons.foreach_get("material_index", slots)
        totals = np.empty(len(mesh.polygons), np.int32)
        mesh.polygons.foreach_get("loop_total", totals)
        verts = np.empty(len(mesh.loops), np.int32)
        mesh.loops.foreach_get("vertex_index", verts)
        lens = coords[np.unique(verts[np.repeat(glass[np.clip(slots, 0, len(glass) - 1)], totals)])]
        if len(lens):
            last = lens[lens[:, 0] <= lens[:, 0].min() + max(0.06 * length, 0.005)]
            if min(np.ptp(last[:, 1]), np.ptp(last[:, 2])) > 0.006:
                how, rear = "lens", last
    if not len(rear):
        rear = coords
    at_u, at_r = float(rear[:, 1].min() + rear[:, 1].max()) * 0.5, float(rear[:, 2].min() + rear[:, 2].max()) * 0.5
    size = float(min(np.ptp(rear[:, 1]), np.ptp(rear[:, 2])))
    return {"point": f * float(lo[0]) + u * at_u + r * at_r, "size": max(size, 0.005), "length": length, "how": how}


# ---------------------------------------------------------------------------------------------------------------------
# The sight in use
# ---------------------------------------------------------------------------------------------------------------------
def evaluated_world(obj, depsgraph):
    try:
        return obj.evaluated_get(depsgraph).matrix_world.copy()
    except (RuntimeError, ReferenceError, AttributeError):
        return obj.matrix_world.copy()


def _direction(world, local):
    vec = world.to_3x3() @ Vector(local)
    return vec.normalized() if vec.length > 1e-9 else Vector(local).normalized()


def weapon_axes(weapon, depsgraph):
    """The weapon's (forward, up) in the world as it is posed now."""
    world = evaluated_world(weapon.root, depsgraph)
    return _direction(world, weapon.forward), _direction(world, weapon.up)


def _object_sockets(scene, parent_uid, attachment=None):
    """Socket empties of a weapon, or of one attachment copy: {normalized name: object}."""
    found = {}
    for obj in armory.armory_objects(scene):
        if obj.get(common.P_ROLE) != "socket":
            continue
        if attachment is None:
            if obj.get(common.P_WEAPON) == parent_uid:
                found.setdefault(_norm(str(obj.get("ta_socket", ""))), obj)
    return found


def mounted_scopes(scene, weapon):
    """The weapon's scopes and sights that are switched on and were put on the weapon (one still at its automatic place
    beside the weapon is not in use)."""
    from . import importer
    return [o for o in armory.attachment_copies(scene, weapon_uid=weapon.uid)
            if o.get(common.P_CATEGORY) == "scopes" and getattr(o, "ta_enabled", True)
            and not importer._at_auto_place(o)]


def _library(scene):
    return {a.uid: a for a in state.get(scene).attachments}


def _scope_line(scene, weapon, copy, depsgraph, library):
    attachment = library.get(copy.get(common.P_ATTACH))
    if attachment is None or attachment.mesh is None:
        return None
    world = evaluated_world(copy, depsgraph)
    gun_forward, _gun_up = weapon_axes(weapon, depsgraph)
    forward, up = Vector(attachment.forward), Vector(attachment.up)
    # The scope looks along the weapon, whichever of its own axes that is: one turned on the rail (or a square one whose
    # shape does not say) is taken as it sits.
    turned = world.to_3x3().inverted_safe() @ gun_forward
    if turned.length > 1e-9:
        turned.normalize()
        axis = max(layout.AXES.values(), key=lambda a: a.dot(turned))
        if axis.dot(turned) > 0.9 and forward.dot(axis) < 0.9:
            forward = axis.copy()
    points = {}
    for socket in attachment.sockets:
        points[_norm(socket.name)] = Vector(socket.location)
    line = _line_from_points(points, forward)
    if line is not None:
        rear, direction = line
        return {"rear": world @ rear, "dir": _direction(world, direction), "how": "its sockets", "size": 0.02,
                "tube": False}
    found = opening(attachment.mesh, forward, up)
    if found is None:
        return None
    return {"rear": world @ found["point"], "dir": _direction(world, forward), "how": found["how"],
            "size": found["size"] * max(world.to_scale()), "tube": found["length"] > 0.115}


def scope_in_use(scene, weapon, depsgraph=None):
    """The mounted scope the eye looks through: the one selected, else the highest line above the weapon (a red dot on
    a scope's back, a magnifier behind it: the user picks by selecting it or by switching the others off)."""
    scopes = mounted_scopes(scene, weapon)
    if not scopes:
        return None
    active = armory._active_object(scene)
    if active in scopes:
        return active
    if len(scopes) == 1:
        return scopes[0]
    library = _library(scene)

    def reach(obj):
        attachment = library.get(obj.get(common.P_ATTACH))
        return len(attachment.mesh.vertices) if attachment is not None and attachment.mesh is not None else 0
    held = state.get(scene).sight_in_use
    kept = next((o for o in scopes if o.get(common.P_ATTACH) == held), None)
    return kept or max(scopes, key=reach)


def _between(coords, mesh, start, end):
    """The points where the mesh's edges run inside start <= x <= end (a long flat slide has no vertices there)."""
    edges = np.empty(len(mesh.edges) * 2, np.int32)
    mesh.edges.foreach_get("vertices", edges)
    a, b = coords[edges[0::2]], coords[edges[1::2]]
    run = b[:, 0] - a[:, 0]
    flat = np.abs(run) < 1e-9
    safe = np.where(flat, 1.0, run)
    first = np.where(flat, 0.0, np.clip((start - a[:, 0]) / safe, 0.0, 1.0))
    last = np.where(flat, 1.0, np.clip((end - a[:, 0]) / safe, 0.0, 1.0))
    points = np.concatenate([a + (b - a) * first[:, None], a + (b - a) * last[:, None]])
    points = points[(points[:, 0] > start - 1e-6) & (points[:, 0] < end + 1e-6)]
    return points if len(points) else coords


def _top_line(weapon, depsgraph):
    """No sockets and no scope: along the top of the weapon's middle, a little above it."""
    mesh = weapon.mesh.data if weapon.mesh is not None else None
    if mesh is None or not len(mesh.vertices):
        return None
    world = evaluated_world(weapon.root, depsgraph)
    f, u, r = layout.frame(weapon.forward, weapon.up)
    co = np.empty(len(mesh.vertices) * 3, np.float32)
    mesh.vertices.foreach_get("co", co)
    coords = co.reshape(-1, 3).astype(np.float64) @ np.array([f, u, r], np.float64).T
    lo, hi = coords.min(axis=0), coords.max(axis=0)
    span = max(float(hi[0] - lo[0]), 1e-6)
    middle = _between(coords, mesh, lo[0] + 0.25 * span, lo[0] + 0.75 * span)
    top = float(np.percentile(middle[:, 1], 99.8))
    side = float((middle[:, 2].min() + middle[:, 2].max()) * 0.5)
    point = f * float(lo[0] + 0.45 * span) + u * (top + 0.004) + r * side
    return {"rear": world @ point, "dir": _direction(world, f), "how": "the top of the weapon (it has no sight sockets)",
            "size": 0.02, "tube": False}


def line_of(scene, weapon, depsgraph):
    """The line the shown weapon is aimed along now: {"sight": attachment uid or "" (its own sights), "label", "rear",
    "dir", "up", "how", "size", "tube"} in the world, or None."""
    if weapon is None or weapon.root is None or weapon.root.name not in bpy_objects():
        return None
    forward, up = weapon_axes(weapon, depsgraph)
    library = _library(scene)
    scope = scope_in_use(scene, weapon, depsgraph)
    if scope is not None:
        line = _scope_line(scene, weapon, scope, depsgraph, library)
        if line is not None:
            attachment = library.get(scope.get(common.P_ATTACH))
            line.update(sight=scope.get(common.P_ATTACH), label=attachment.name, up=up, object=scope)
            return line
    points = {name: evaluated_world(obj, depsgraph).translation
              for name, obj in _object_sockets(scene, weapon.uid).items()}
    found = _line_from_points(points, forward)
    if found is not None:
        line = {"rear": found[0], "dir": found[1], "how": "its sight sockets", "size": 0.01, "tube": False}
    else:
        line = _top_line(weapon, depsgraph)
        if line is None:
            return None
    line.update(sight=IRONS, label=IRONS_LABEL, up=up, object=None)
    return line


def bpy_objects():
    import bpy  # type: ignore
    return bpy.data.objects


def eye_distance(weapon, line, depsgraph):
    """How far behind the rear sight the eye goes by default (metres): close to a scope's glass, an arm's bend behind an
    open sight, and never in front of the weapon's rear third (a rear sight far down the barrel, as on an AK)."""
    wanted = 0.09 if line["tube"] else 0.15
    mesh = weapon.mesh.data if weapon.mesh is not None else None
    if mesh is None or not len(mesh.vertices):
        return wanted
    world = evaluated_world(weapon.root, depsgraph)
    forward, _up = weapon_axes(weapon, depsgraph)
    corners = [world @ Vector(c) for c in weapon.mesh.bound_box]
    along = [c.dot(forward) for c in corners]
    back, front = min(along), max(along)
    if front - back < 0.45:       # a pistol: held out in front
        return max(wanted, 0.30)
    eye = line["rear"].dot(forward) - wanted
    limit = back + 0.30 * (front - back)
    return wanted + max(0.0, eye - limit)


def aimed_matrix(line, distance, height=0.0, side=0.0):
    """The camera (Blender axes: it looks along its -Z, +Y up) on the line, `distance` behind the rear sight, level with
    the weapon."""
    forward = line["dir"].normalized()
    up = line["up"] - forward * line["up"].dot(forward)
    up = up.normalized() if up.length > 1e-6 else Vector((0.0, 0.0, 1.0))
    right = forward.cross(up).normalized()
    up = right.cross(forward).normalized()
    eye = line["rear"] - forward * distance + up * height + right * side
    return camera_matrix(eye, forward, up)


def camera_matrix(eye, forward, up):
    right = forward.cross(up).normalized()
    up = right.cross(forward).normalized()
    rotation = Matrix((right, up, -forward)).transposed()
    return Matrix.Translation(eye) @ rotation.to_4x4()
