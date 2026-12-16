"""Where things go: a weapon's or attachment's forward axis, and the automatic places of attachments around a weapon.

Everything here works in an item's own space (Blender axes, metres). A frame is (forward F, up U, right R = F x U).
Unreal's usual weapon frames: a gun with its barrel along Unreal +X is +X here, along Unreal +Y is -Y here (the Y flip).

Zones, each row of items spread along the weapon and stacked away from it when a row is full:
  scopes         above the weapon, centred over its sights (or its middle)
  lasers_lights  to its right, along the front half
  underbarrels   under the front half
  stocks         behind it, at the stock's height
  grips          under the back half
  muzzles        in front of the muzzle, on the bore line
  other          to its left, along its middle
"""

import numpy as np
from mathutils import Matrix, Vector  # type: ignore

AXES = {
    "+X": Vector((1.0, 0.0, 0.0)), "-X": Vector((-1.0, 0.0, 0.0)),
    "+Y": Vector((0.0, 1.0, 0.0)), "-Y": Vector((0.0, -1.0, 0.0)),
}
UNREAL_TO_BLENDER_AXIS = {"+X": "+X", "-X": "-X", "+Y": "-Y", "-Y": "+Y"}
UP = Vector((0.0, 0.0, 1.0))

GAP_MIN = 0.03         # metres between a weapon and its attachments, at least
GAP_PER_LENGTH = 0.05  # plus this much of the weapon's length
SPACING = 0.02         # between attachments of one row


def _socket_points(sockets, *needles):
    points = []
    for socket in sockets or []:
        name = socket.get("name", "").lower()
        if any(n in name for n in needles):
            m = socket.get("matrix")
            if m and len(m) == 16:
                points.append(Vector((m[3], m[7], m[11])))
    return points


def detect_forward(positions, sockets, setting, is_weapon):
    """(forward vector, how it was found). setting: "AUTO" or an Unreal axis "+X" / "-X" / "+Y" / "-Y"."""
    if setting in UNREAL_TO_BLENDER_AXIS:
        return AXES[UNREAL_TO_BLENDER_AXIS[setting]].copy(), "setting"
    if positions is None or len(positions) == 0:
        return AXES["+X"].copy(), "default"
    lo = positions.min(axis=0)
    hi = positions.max(axis=0)
    center = Vector(((lo + hi) * 0.5).tolist())
    extent = hi - lo
    muzzles = _socket_points(sockets, "muzzle", "barrel_end", "barrelend")
    if is_weapon and muzzles:
        d = muzzles[0] - center
        if abs(d.x) >= abs(d.y) and abs(d.x) > 1e-4:
            return (AXES["+X"] if d.x > 0 else AXES["-X"]).copy(), "muzzle socket"
        if abs(d.y) > 1e-4:
            return (AXES["+Y"] if d.y > 0 else AXES["-Y"]).copy(), "muzzle socket"
    axis = 0 if extent[0] >= extent[1] else 1
    default = AXES["+X"] if axis == 0 else AXES["-Y"]   # Unreal +X or +Y forward
    if not is_weapon or extent[axis] <= 1e-6:
        return default.copy(), "longest side"
    # A gun's front end (barrel) is thinner than its back end (stock, grip): compare the end slices' cross sections.
    along = positions[:, axis]
    span = extent[axis]
    other = 1 - axis

    def section(mask):
        if not mask.any():
            return 0.0
        pts = positions[mask]
        return float(np.ptp(pts[:, other]) * np.ptp(pts[:, 2]))

    low_end = section(along <= lo[axis] + 0.12 * span)
    high_end = section(along >= hi[axis] - 0.12 * span)
    if max(low_end, high_end) <= 0.0 or abs(low_end - high_end) / max(low_end, high_end) < 0.15:
        return default.copy(), "longest side"
    sign = 1.0 if high_end < low_end else -1.0
    vec = Vector((0.0, 0.0, 0.0))
    vec[axis] = sign
    return vec, "thin end"


def frame(forward, up=UP):
    f = Vector(forward).normalized()
    u = Vector(up).normalized()
    if abs(f.dot(u)) > 0.99:
        u = Vector((0.0, 0.0, 1.0)) if abs(f.z) < 0.9 else Vector((1.0, 0.0, 0.0))
    u = (u - f * f.dot(u)).normalized()
    r = f.cross(u)
    return f, u, r


def align_matrix(from_forward, from_up, to_forward, to_up):
    """The rotation (4x4) that turns an item's (forward, up) onto (to_forward, to_up)."""
    f0, u0, r0 = frame(from_forward, from_up)
    f1, u1, r1 = frame(to_forward, to_up)
    a = Matrix((f0, u0, r0)).transposed()   # columns = source frame
    b = Matrix((f1, u1, r1)).transposed()
    return (b @ a.inverted()).to_4x4()


class WeaponShape:
    """A weapon's extents along its own frame, plus the points the zones use."""

    def __init__(self, positions, sockets, forward, up=UP):
        self.F, self.U, self.R = frame(forward, up)
        pts = np.asarray(positions, np.float64) if positions is not None and len(positions) else np.zeros((1, 3))
        basis = np.array([self.F, self.U, self.R], np.float64)
        coords = pts @ basis.T            # (N, 3): f, u, r
        self.lo = coords.min(axis=0)
        self.hi = coords.max(axis=0)
        self.length = float(self.hi[0] - self.lo[0])
        self.gap = max(GAP_MIN, GAP_PER_LENGTH * self.length)
        f = coords[:, 0]
        span = max(self.length, 1e-6)
        front = coords[f >= self.hi[0] - 0.03 * span]
        back = coords[f <= self.lo[0] + 0.10 * span]
        self.bore_u = float(front[:, 1].mean()) if len(front) else float((self.lo[1] + self.hi[1]) * 0.5)
        self.bore_r = float(front[:, 2].mean()) if len(front) else 0.0
        self.stock_u = float((back[:, 1].min() + back[:, 1].max()) * 0.5) if len(back) else self.bore_u
        self.muzzle_f = float(self.hi[0])
        muzzles = _socket_points(sockets, "muzzle", "barrel_end", "barrelend")
        if muzzles:
            m = muzzles[0]
            self.muzzle_f = max(float(m.dot(self.F)), float(self.hi[0]) - 0.05 * span)
            self.bore_u = float(m.dot(self.U))
            self.bore_r = float(m.dot(self.R))
        sights = _socket_points(sockets, "sight", "scope", "optic")
        if sights:
            self.sight_f = float(sum((p.dot(self.F) for p in sights)) / len(sights))
        else:
            self.sight_f = float(self.lo[0] + 0.45 * span)

    def to_local(self, f, u, r):
        return self.F * f + self.U * u + self.R * r


class Item:
    """An attachment to place: its oriented extents (after turning onto the weapon's frame)."""

    def __init__(self, key, corners_local, rotation, shape):
        self.key = key
        pts = [rotation @ Vector(c) for c in corners_local]
        f = [p.dot(shape.F) for p in pts]
        u = [p.dot(shape.U) for p in pts]
        r = [p.dot(shape.R) for p in pts]
        self.lo = (min(f), min(u), min(r))
        self.hi = (max(f), max(u), max(r))
        self.size = tuple(max(h - l, 0.005) for l, h in zip(self.lo, self.hi))
        self.rotation = rotation


# axis indices in (f, u, r)
_F, _U, _R = 0, 1, 2


def _zone(category, shape):
    """(spread axis, spread mode, spread start/centre, spread limit, stack axis, stack base, stack dir, centre first row,
    third axis, third centre)."""
    lo, hi, g = shape.lo, shape.hi, shape.gap
    mid_f = float((lo[0] + hi[0]) * 0.5)
    length = max(shape.length, 0.05)
    mid_u = float((lo[1] + hi[1]) * 0.5)
    if category == "scopes":
        return (_F, "centre", shape.sight_f, max(length, 0.25), _U, float(hi[1]) + g, +1, False, _R, shape.bore_r)
    if category == "muzzles":
        return (_F, "forward", shape.muzzle_f + g, max(0.6 * length, 0.3), _U, shape.bore_u, +1, True, _R, shape.bore_r)
    if category == "underbarrels":   # centred under the front half
        return (_F, "centre", float((mid_f + hi[0]) * 0.5), max(0.5 * length, 0.12), _U, float(lo[1]) - g, -1, False,
                _R, shape.bore_r)
    if category == "grips":          # centred under the back half
        return (_F, "centre", float((lo[0] + mid_f) * 0.5), max(0.5 * length, 0.12), _U, float(lo[1]) - g, -1, False,
                _R, shape.bore_r)
    if category == "stocks":
        return (_F, "backward", float(lo[0]) - g, max(0.5 * length, 0.3), _U, shape.stock_u, +1, True, _R, shape.bore_r)
    if category == "lasers_lights":
        return (_F, "centre", float((mid_f + hi[0]) * 0.5), max(0.6 * length, 0.2), _R, float(hi[2]) + g, +1, False,
                _U, mid_u)
    # other
    return (_F, "centre", mid_f, max(length, 0.25), _R, float(lo[2]) - g, -1, False, _U, mid_u)


def _overlap(lo, hi, lo2, hi2):
    return all(lo[a] < hi2[a] - 1e-4 and hi[a] > lo2[a] + 1e-4 for a in range(3))


def place(category, items, shape, occupied=None):
    """{item key: 4x4 matrix in the weapon's space} for the items of one category, in order.

    occupied: boxes ((f, u, r) low, high) already taken around the weapon, the weapon's own box included when given; a
    row that would overlap one moves on along its stack direction, and the row's boxes are added to it. Pass one list
    for every kind of a weapon so no two kinds overlap (short weapons with many attachments)."""
    if not items:
        return {}
    spread, mode, start, limit, stack, base, stack_dir, centre_first, third, third_centre = _zone(category, shape)
    rows, row, used = [], [], 0.0
    for item in items:
        need = item.size[spread] + (SPACING if row else 0.0)
        if row and used + need > limit:
            rows.append(row)
            row, used, need = [], 0.0, item.size[spread]
        row.append(item)
        used += need
    if row:
        rows.append(row)

    taken = occupied if occupied is not None else []
    result = {}
    stack_pos = base
    for index, row in enumerate(rows):
        total = sum(i.size[spread] for i in row) + SPACING * (len(row) - 1)
        centred = index == 0 and centre_first   # the first row sits on the line (bore, stock), later rows stack away
        pos = start - total * 0.5 if mode == "centre" else start
        boxes = []
        for item in row:
            lo = [0.0, 0.0, 0.0]
            if mode == "backward":
                lo[spread] = pos - item.size[spread]
                pos = lo[spread] - SPACING
            else:
                lo[spread] = pos
                pos += item.size[spread] + SPACING
            if centred:
                lo[stack] = base - item.size[stack] * 0.5
            else:
                lo[stack] = stack_pos if stack_dir > 0 else stack_pos - item.size[stack]
            lo[third] = third_centre - item.size[third] * 0.5
            boxes.append((item, lo))
        # Clear of what is already there: the whole row moves on along its stack direction.
        for _attempt in range(256):
            push = 0.0
            for item, lo in boxes:
                hi = [lo[a] + item.size[a] for a in range(3)]
                for lo2, hi2 in taken:
                    if _overlap(lo, hi, lo2, hi2):
                        need = (hi2[stack] + SPACING - lo[stack]) if stack_dir > 0 else (hi[stack] - lo2[stack] + SPACING)
                        push = max(push, need)
            if push <= 0.0:
                break
            for _item, lo in boxes:
                lo[stack] += stack_dir * push
        for item, lo in boxes:
            hi = [lo[a] + item.size[a] for a in range(3)]
            taken.append((tuple(lo), tuple(hi)))
            # Move the item so its oriented box's low corner lands on lo.
            t = [lo[a] - item.lo[a] for a in range(3)]
            translation = shape.to_local(t[0], t[1], t[2])
            result[item.key] = Matrix.Translation(translation) @ item.rotation
        if stack_dir > 0:
            stack_pos = max(lo[stack] + item.size[stack] for item, lo in boxes) + SPACING
        else:
            stack_pos = min(lo[stack] for _item, lo in boxes) - SPACING
    return result


def weapon_box(shape):
    """The weapon's own box in its frame, for place()'s occupied list."""
    return (tuple(float(x) for x in shape.lo), tuple(float(x) for x in shape.hi))


def bbox_corners(lo, hi):
    return [(x, y, z) for x in (lo[0], hi[0]) for y in (lo[1], hi[1]) for z in (lo[2], hi[2])]
