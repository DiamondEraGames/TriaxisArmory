# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""All Actions: every action of the file in one grid that fills the window.

The Action Editor's own dropdown is a short search list. A button right before it (and Shift+A over the Action Editor)
opens a grid with every action, column after column, each weapon's under the weapon's name. Click one to play it, exactly
like picking it in the dropdown. Esc or a click outside closes the grid.

The rows get smaller until everything fits the window; what still does not fit is behind "More". "Filter..." keeps the
actions whose name has every typed word. The button only shows in files with TriaxisArmory weapons.
"""

import math
import re

import bpy  # type: ignore
from bpy.props import BoolProperty, IntProperty, StringProperty  # type: ignore

from . import armory, state

MAX_PAGES = 8                     # "More" pages after the first
MIN_GROUP = 4                     # a name's beginning becomes a heading once this many actions share it
ROW_SCALES = (1.0, 0.95, 0.9, 0.85, 0.8, 0.75, 0.7)
# The room (in UI units) an entry needs around its text so that Blender does not shorten it with "..."
PAD_ITEM, PAD_HEADING, PAD_ICON_BUTTON = 0.7, 0.8, 1.7

_SESSION = {"grouped": True, "filter": ""}
_CACHE = {"key": None, "plan": None}
_TEXT_WIDTHS = {}
_HOOK = {"selector": None, "header": None, "keymaps": []}


# ---------------------------------------------------------------------------------------------------------------------
# The layout (no Blender data in here)
# ---------------------------------------------------------------------------------------------------------------------
def _order(name):
    return (name.lower(), name)


def _alnum(text):
    return re.sub(r"[\W_]+", "", text.lower())


def filter_names(names, text, headings=None):
    """The names that contain every typed word, in the name or in its weapon's name; punctuation does not matter
    ("ak74u" finds AK-74U)."""
    words = text.lower().split()
    result = []
    for name in names:
        hay = "{} {}".format(name, (headings or {}).get(name, "")).lower()
        flat = _alnum(hay)
        if all(word in hay or (_alnum(word) and _alnum(word) in flat) for word in words):
            result.append(name)
    return result


def group_names(names, min_group=MIN_GROUP):
    """[(heading, [names])]: names that start alike (up to a "_") together, "" for the rest. Small groups join the
    group of their shorter beginning."""
    ordered = sorted(names, key=_order)
    everything = set(ordered)
    count = {}
    for name in ordered:
        parts = name.split("_")
        for k in range(1, len(parts)):
            start = "_".join(parts[:k])
            count[start] = count.get(start, 0) + 1
    heading_of = {}
    for name in ordered:
        parts = name.split("_")
        starts = ("_".join(parts[:k]) for k in range(len(parts) - 1, 0, -1))
        heading_of[name] = next((s for s in starts if count.get(s, 0) >= min_group and s not in everything), "")
    changed = True
    while changed:
        changed = False
        sizes = {}
        for heading in heading_of.values():
            sizes[heading] = sizes.get(heading, 0) + 1
        for name, heading in heading_of.items():
            if heading and sizes[heading] < min_group:
                heading_of[name] = heading.rpartition("_")[0]
                changed = True
    groups = {}
    for name in ordered:
        groups.setdefault(heading_of[name], []).append(name)
    return list(groups.items())


def _label(name, heading):
    """What is left of a name under its heading."""
    if heading and len(name) > len(heading) + 1 and name.lower().startswith(heading.lower()) \
            and name[len(heading)] in "_- .":
        return name[len(heading) + 1:]
    return name


def build_blocks(names, grouped, weapon_of=None):
    """[(heading or None, [(name, label)])]: each weapon's actions under its name, then the others by their beginnings."""
    if not grouped:
        return [(None, [(name, name) for name in sorted(names, key=_order)])]
    weapon_of = weapon_of or {}
    weapons, others = {}, []
    for name in sorted(names, key=_order):
        if weapon_of.get(name):
            weapons.setdefault(weapon_of[name], []).append(name)
        else:
            others.append(name)
    blocks = [(weapon, [(n, _label(n, weapon)) for n in weapons[weapon]]) for weapon in sorted(weapons, key=_order)]
    for heading, members in group_names(others):
        blocks.append((heading or "Other", [(n, _label(n, heading)) for n in members]))
    return blocks


def build_columns(blocks, rows, first=()):
    """Columns of at most `rows` entries: ("H", heading) and ("A", name, label). A block that runs over a column repeats
    its heading; a heading never stands alone at the bottom."""
    rows = max(int(rows), len(first) + 4, 5)
    columns, column = [], list(first)
    for heading, items in blocks:
        if heading is not None:
            if column and rows - len(column) < min(1 + len(items), 3):
                columns.append(column)
                column = []
            column.append(("H", heading))
        for name, label in items:
            if len(column) >= rows:
                columns.append(column)
                column = [("H", heading)] if heading is not None else []
            column.append(("A", name, label))
    if column:
        columns.append(column)
    return columns


def paginate(widths, room, gap, first_min=0.0):
    """Column indices per page, so that a page's columns fit into `room`."""
    pages, page, used = [], [], 0.0
    for index, width in enumerate(widths):
        if page and used + gap + width > room:
            pages.append(page)
            page, used = [], 0.0
        used += gap + width if page else max(width, first_min)
        page.append(index)
    if page:
        pages.append(page)
    return pages


def plan_grid(blocks, first, room_w, room_h, row_px, gap, entry_width, more_width):
    """{"scale", "pages": [[column]], "widths": [[px]]}: the tallest rows with which everything fits, else pages."""
    def widths_of(columns):
        return [max(entry_width(entry) for entry in column) for column in columns]

    for scale in ROW_SCALES:
        columns = build_columns(blocks, max(5, int(room_h // row_px(scale))), first)
        widths = widths_of(columns)
        if sum(widths) + gap * (len(widths) - 1) <= room_w:
            return {"scale": scale, "pages": [columns], "widths": [widths]}
    # Pages, with one row of each page's first column kept free for "More".
    scale = ROW_SCALES[-1]
    columns = build_columns(blocks, max(6, int(room_h // row_px(scale))) - 1, first)
    widths = widths_of(columns)
    indices = paginate(widths, room_w, gap, more_width)
    pages = [[list(columns[i]) for i in page] for page in indices]
    page_widths = [[widths[i] for i in page] for page in indices]
    shown, shown_widths = pages[:MAX_PAGES + 1], page_widths[:MAX_PAGES + 1]
    for index in range(len(shown) - 1):
        shown[index][0].insert(len(first) if index == 0 else 0, ("M", index + 1))
        shown_widths[index][0] = max(shown_widths[index][0], more_width)
    if len(pages) > len(shown):
        hidden = sum(1 for page in pages[len(shown):] for column in page for entry in column if entry[0] == "A")
        shown[-1][-1].append(("H", "+{} more: use Filter".format(hidden)))
    return {"scale": scale, "pages": shown, "widths": shown_widths}


# ---------------------------------------------------------------------------------------------------------------------
# Blender
# ---------------------------------------------------------------------------------------------------------------------
def _other_grid():
    """Another add-on already puts such a grid into the Action Editor: one is enough."""
    return hasattr(bpy.types, "CK_OT_action_grid")


def _target(context):
    """What the Action Editor's dropdown gives an action to: the active object, or its shape keys."""
    obj = getattr(context, "object", None)
    space = getattr(context, "space_data", None)
    if obj is not None and space is not None and getattr(space, "mode", "") == "SHAPEKEY":
        return getattr(obj.data, "shape_keys", None)
    return obj


def _usable(context):
    space = getattr(context, "space_data", None)
    scene = getattr(context, "scene", None)
    return (space is not None and space.type == "DOPESHEET_EDITOR" and space.mode in {"ACTION", "SHAPEKEY"}
            and scene is not None and hasattr(scene, "triaxis_armory") and len(scene.triaxis_armory.weapons) > 0
            and _target(context) is not None and not _other_grid())


def _metrics(context):
    """(UI scale, a UI unit in pixels, the text's height in pixels), as Blender's own UI works them out."""
    system = context.preferences.system
    scale = float(system.ui_scale) or 1.0
    unit = int(math.floor(18.0 * scale + 0.5)) + 2 * (int(system.pixel_size) or 1)
    try:
        points = float(context.preferences.ui_styles[0].widget.points)
    except (AttributeError, IndexError):
        points = 11.0
    return scale, unit, points * scale


def _room(context, scale, unit):
    """(width in UI units, width in pixels, height in pixels) of a popover that fills the window. Blender keeps 10
    pixels free around it, and the popover half a unit inside."""
    window = getattr(context, "window", None)
    width = int(getattr(window, "width", 0) or 1920)
    height = int(getattr(window, "height", 0) or 1080)
    units = max(10, int((width - 20 - unit - unit // 2) // unit))
    return units, units * unit, max(height - int(10 * scale) - 10 - unit - unit // 2, 6 * unit)


def _text_width(text, size):
    key = (text, size)
    if key not in _TEXT_WIDTHS:
        try:
            import blf  # type: ignore
            blf.size(0, size)
            _TEXT_WIDTHS[key] = blf.dimensions(0, text)[0] * 1.03 + 2.0
        except (ImportError, RuntimeError, TypeError):
            return len(text) * size * 0.6
    return _TEXT_WIDTHS[key]


def _first_entries(found):
    entries = [("T", "Full names" if _SESSION["grouped"] else "Group by weapon")]
    if _SESSION["filter"]:
        return entries + [("F", "Filter: {} ({})".format(_SESSION["filter"], found)), ("C", "Clear filter")]
    return entries + [("F", "Filter...")]


def weapon_names(scene):
    """{action name: the weapon it belongs to}."""
    weapons = {w.uid: w.name for w in state.get(scene).weapons}
    result = {}
    for action in bpy.data.actions:
        weapon = weapons.get(armory.weapon_of_action(action))
        if weapon:
            result[action.name] = weapon
    return result


def make_plan(context, keep=False):
    """The grid for this file and this window. keep: a further page of the grid that is open."""
    actions = sorted(bpy.data.actions, key=lambda a: (_order(a.name), a.library.filepath if a.library else ""))
    names = tuple(a.name for a in actions)
    if keep and _CACHE["plan"] is not None and _CACHE["key"][0] == names:
        return _CACHE["plan"]
    weapon_of = weapon_names(context.scene)
    scale, unit, size = _metrics(context)
    units, room_w, room_h = _room(context, scale, unit)
    key = (names, tuple(sorted(weapon_of.items())), units, room_h, unit, size, _SESSION["grouped"], _SESSION["filter"])
    if _CACHE["key"] == key:
        return _CACHE["plan"]
    found = filter_names(names, _SESSION["filter"], weapon_of)
    more = _text_width("More (0000)", size) + PAD_ICON_BUTTON * unit

    def entry_width(entry):
        if entry[0] == "M":
            return more
        pad = {"A": PAD_ITEM, "H": PAD_HEADING}.get(entry[0], PAD_ICON_BUTTON)
        return _text_width(entry[2] if entry[0] == "A" else entry[1], size) + pad * unit

    plan = plan_grid(build_blocks(found, _SESSION["grouped"], weapon_of), tuple(_first_entries(len(found))), room_w,
                     room_h, lambda s: math.ceil(unit * s), int(8 * scale), entry_width, more)
    # A linked action can have the same name as one of this file: each entry carries its action's own number.
    numbers = {}
    for action in actions:
        numbers.setdefault(action.name, []).append(action.session_uid)
    for page in plan["pages"]:
        for column in page:
            for index, entry in enumerate(column):
                if entry[0] == "A":
                    left = numbers[entry[1]]
                    column[index] = ("A", entry[1], entry[2], left.pop(0) if len(left) > 1 else left[0],
                                     entry_width(entry) / unit)
    plan.update(units=units, unit=unit, found=len(found), total=len(names))
    _CACHE["key"], _CACHE["plan"] = key, plan
    return plan


def draw_grid(layout, context, page, plan):
    if not plan["total"]:
        layout.label(text="No actions in this file", icon="INFO")
        return
    data = getattr(_target(context), "animation_data", None)
    current = data.action.session_uid if data is not None and data.action is not None else None
    row = layout.row()
    row.alignment = "LEFT"
    for entries, width in zip(plan["pages"][page], plan["widths"][page]):
        column = row.column(align=True)
        column.ui_units_x = width / plan["unit"]
        column.scale_y = plan["scale"]
        column.emboss = "PULLDOWN_MENU"
        for entry in entries:
            kind = entry[0]
            if kind == "A":
                line = column.row(align=True)
                line.alignment = "LEFT"
                cell = line.row(align=True)          # as wide as its text, at the column's left edge
                cell.ui_units_x = entry[4]
                op = cell.operator(TRIAXIS_OT_action_grid_set.bl_idname, text=entry[2], depress=entry[3] == current)
                op.number, op.name = entry[3], entry[1]
            elif kind == "H":
                line = column.row(align=True)
                line.active = False
                line.label(text=entry[1])
            elif kind == "T":
                column.operator(TRIAXIS_OT_action_grid_names.bl_idname, text=entry[1],
                                icon="SORTALPHA" if _SESSION["grouped"] else "OUTLINER_COLLECTION")
            elif kind == "F":
                line = column.row(align=True)
                line.operator_context = "INVOKE_REGION_WIN"
                line.operator(TRIAXIS_OT_action_grid_filter.bl_idname, text=entry[1], icon="FILTER")
            elif kind == "C":
                column.operator(TRIAXIS_OT_action_grid_filter.bl_idname, text=entry[1], icon="X").clear = True
            elif kind == "M":
                left = sum(1 for p in plan["pages"][entry[1]:] for c in p for e in c if e[0] == "A")
                column.operator(TRIAXIS_OT_action_grid.bl_idname, text="More ({})".format(left),
                                icon="FORWARD").page = entry[1]


def open_grid(context, page=0):
    plan = make_plan(context, keep=page > 0)
    page = page if page < len(plan["pages"]) else 0

    def draw(popover, inner):
        draw_grid(popover.layout, inner, page, plan)

    context.window_manager.popover(draw, ui_units_x=plan["units"], from_active_button=False)


class TRIAXIS_OT_action_grid(bpy.types.Operator):
    """Show every action of this file in a grid that fills the window, each weapon's together. Click one to play it"""
    bl_idname = "triaxis_armory.action_grid"
    bl_label = "All Actions"

    page: IntProperty(options={"HIDDEN", "SKIP_SAVE"})

    @classmethod
    def poll(cls, context):
        return _usable(context)

    def execute(self, context):
        open_grid(context, self.page)
        return {"FINISHED"}


class TRIAXIS_OT_action_grid_set(bpy.types.Operator):
    """Play this action, like picking it in the Action Editor's dropdown"""
    bl_idname = "triaxis_armory.action_grid_set"
    bl_label = "Play Action"
    bl_options = {"REGISTER", "UNDO", "INTERNAL"}

    number: IntProperty(options={"HIDDEN", "SKIP_SAVE"})
    name: StringProperty(options={"HIDDEN", "SKIP_SAVE"})

    @classmethod
    def description(cls, _context, properties):
        return properties.name or cls.__doc__

    def execute(self, context):
        target = _target(context)
        action = next((a for a in bpy.data.actions if a.session_uid == self.number), None) if self.number else None
        action = action or bpy.data.actions.get(self.name)
        if target is None or action is None:
            self.report({"ERROR"}, "{} is not in this file any more.".format(self.name))
            return {"CANCELLED"}
        data = target.animation_data or target.animation_data_create()
        if data.use_tweak_mode:
            self.report({"ERROR"}, "Leave the NLA's Tweak Mode first (Tab in the NLA editor).")
            return {"CANCELLED"}
        if data.action == action:
            return {"CANCELLED"}
        try:
            data.action = action
        except (TypeError, RuntimeError, AttributeError) as error:
            self.report({"ERROR"}, "{} cannot play here: {}".format(action.name, error))
            return {"CANCELLED"}
        return {"FINISHED"}


class TRIAXIS_OT_action_grid_names(bpy.types.Operator):
    """Switch between short names under each weapon and full names from A to Z"""
    bl_idname = "triaxis_armory.action_grid_names"
    bl_label = "Full Names or Groups"
    bl_options = {"INTERNAL"}

    def execute(self, context):
        _SESSION["grouped"] = not _SESSION["grouped"]
        if _usable(context):
            open_grid(context)
        return {"FINISHED"}


class TRIAXIS_OT_action_grid_filter(bpy.types.Operator):
    """Show only the actions whose name has every word you type"""
    bl_idname = "triaxis_armory.action_grid_filter"
    bl_label = "Filter Actions"
    bl_options = {"INTERNAL"}

    text: StringProperty(name="Contains", options={"SKIP_SAVE"})
    clear: BoolProperty(options={"HIDDEN", "SKIP_SAVE"})

    def invoke(self, context, _event):
        if self.clear:
            return self.execute(context)
        self.text = _SESSION["filter"]
        return context.window_manager.invoke_props_dialog(self, width=360, title="Filter Actions", confirm_text="Show")

    def draw(self, _context):
        self.layout.activate_init = True
        self.layout.prop(self, "text", text="", icon="VIEWZOOM")

    def execute(self, context):
        _SESSION["filter"] = "" if self.clear else self.text.strip()
        if _usable(context):
            open_grid(context)
        return {"FINISHED"}


CLASSES = (TRIAXIS_OT_action_grid, TRIAXIS_OT_action_grid_set, TRIAXIS_OT_action_grid_names,
           TRIAXIS_OT_action_grid_filter)


# ---------------------------------------------------------------------------------------------------------------------
# The button before the Action Editor's dropdown, and Shift+A
# ---------------------------------------------------------------------------------------------------------------------
def _button(layout, context):
    if _usable(context):
        layout.operator(TRIAXIS_OT_action_grid.bl_idname, icon="IMGDISPLAY")


def _header_class():
    try:
        from bl_ui.space_dopesheet import DOPESHEET_HT_editor_buttons  # type: ignore
        return DOPESHEET_HT_editor_buttons
    except ImportError:
        return None


def _selector(cls, context, layout):
    try:
        _button(layout, context)
    except Exception:  # noqa: BLE001  (never break Blender's own header)
        pass
    return _HOOK["selector"].__func__(cls, context, layout)


def _header(self, context):
    _button(self.layout, context)


def register():
    for cls in CLASSES:
        bpy.utils.register_class(cls)
    header = _header_class()
    selector = header.__dict__.get("_draw_action_selector") if header is not None else None
    if _HOOK["selector"] is not None:
        pass                                # still there from before, under another add-on's
    elif isinstance(selector, classmethod):
        _HOOK["selector"] = selector
        header._draw_action_selector = classmethod(_selector)
    else:                                   # a Blender whose header is built another way: at the end of the header
        _HOOK["header"] = _header
        bpy.types.DOPESHEET_HT_header.append(_header)
    config = bpy.context.window_manager.keyconfigs.addon if bpy.context.window_manager else None
    if config is not None:
        keymap = config.keymaps.new(name="Dopesheet", space_type="DOPESHEET_EDITOR")
        _HOOK["keymaps"].append((keymap, keymap.keymap_items.new(TRIAXIS_OT_action_grid.bl_idname, "A", "PRESS",
                                                                 shift=True)))


def unregister():
    for keymap, item in _HOOK["keymaps"]:
        try:
            keymap.keymap_items.remove(item)
        except (RuntimeError, ReferenceError):
            pass
    _HOOK["keymaps"].clear()
    if _HOOK["selector"] is not None:
        header = _header_class()
        current = header.__dict__.get("_draw_action_selector")
        if isinstance(current, classmethod) and current.__func__ is _selector:   # (another add-on may have wrapped ours)
            header._draw_action_selector = _HOOK["selector"]
            _HOOK["selector"] = None
    if _HOOK["header"] is not None:
        bpy.types.DOPESHEET_HT_header.remove(_HOOK["header"])
        _HOOK["header"] = None
    _CACHE["key"] = _CACHE["plan"] = None
    for cls in reversed(CLASSES):
        bpy.utils.unregister_class(cls)
