# SPDX-FileCopyrightText: 2026 Diamond Era Games
# SPDX-License-Identifier: MIT
"""The Blender side of the TriaxisArmory bridge folder (one per Windows user, shared by every Unreal project):

    %LOCALAPPDATA%/TriaxisArmory/Bridge  (or $TRIAXIS_ARMORY_BRIDGE)
      Blenders/<pid>.json   this Blender: pid, the .blend it has open, time (every 2 s). Unreal sends an import for a
                            .blend to the Blender that has it open instead of starting another one.
      Requests/<id>.json    an import Unreal wants done: the export folder, the .blend, which Blender (pid) takes it.
                            Claimed by renaming it, so it is done once.
      Exports/<id>/         Unreal's export: manifest.json, meshes (.ckmesh), textures.
      Results/<id>.json     what Blender did (Unreal shows it as a notification), or what Unreal did (Blender shows it).
      Unreals/<pid>.json    each open Unreal project with TriaxisArmory (every 2 s): where Send to Unreal can send.
      ToUnreal/<id>.json    what Blender wants built in Unreal: the send folder and which Unreal (pid) takes it.
      Unitys, ToUnity       the same two for Unity projects.
      Sends/<id>/           the send itself: scene.json, the character, its textures and animations (sender.py).

Every file is written under a temporary name and renamed, so neither side reads half a file.
"""

import json
import os
import sys
import time
import traceback

import bpy  # type: ignore

from . import common

_STATE = {"running": False, "last_beat": 0.0, "busy": False}
BEAT_SECONDS = 2.0


def user_data_dir():
    """The per-user folder Unreal (FPlatformProcess::UserSettingsDir) and Unity use too: %LOCALAPPDATA% on Windows,
    ~/Library/Application Support on macOS, ~/.config on Linux."""
    if sys.platform == "win32":
        return os.environ.get("LOCALAPPDATA") or os.path.join(os.path.expanduser("~"), "AppData", "Local")
    if sys.platform == "darwin":
        return os.path.join(os.path.expanduser("~"), "Library", "Application Support")
    return os.path.join(os.path.expanduser("~"), ".config")


def bridge_dir():
    override = os.environ.get("TRIAXIS_ARMORY_BRIDGE")
    if override:
        return os.path.abspath(override)
    return os.path.join(user_data_dir(), "TriaxisArmory", "Bridge")


def _write_json(path, payload):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    temp = "{}.{}.tmp".format(path, os.getpid())
    with open(temp, "w", encoding="utf-8") as handle:
        json.dump(payload, handle, indent=1)
    os.replace(temp, path)


def beat(force=False):
    now = time.time()
    if not force and now - _STATE["last_beat"] < BEAT_SECONDS:
        return
    # Blender enables add-ons (Preferences, start-up, extensions) with bpy.data restricted: no file name yet then.
    # The timer beats again half a second later with the real one.
    filepath = getattr(bpy.data, "filepath", None)
    if filepath is None:
        return
    _STATE["last_beat"] = now
    try:
        _write_json(os.path.join(bridge_dir(), "Blenders", "{}.json".format(os.getpid())), {
            "pid": os.getpid(),
            "file": filepath,
            "time": now,
            "blender": bpy.app.version_string,
            "addon": ".".join(map(str, common.ADDON_VERSION)),
            "background": bool(bpy.app.background),
            "busy": _STATE["busy"],
        })
    except OSError:
        pass


def _drop_beat():
    try:
        os.remove(os.path.join(bridge_dir(), "Blenders", "{}.json".format(os.getpid())))
    except OSError:
        pass


def write_result(request_id, result, folder=None):
    """Writes the result where the request came from (its bridge_dir), else into this Blender's bridge folder."""
    _write_json(os.path.join(folder or bridge_dir(), "Results", "{}.json".format(request_id)), result)


CLAIM_STALE_SECONDS = 120.0


def _retry(action, seconds=3.0):
    """Runs action, again while another process has the file open (Windows sharing violation)."""
    end = time.time() + seconds
    while True:
        try:
            return action()
        except PermissionError:
            if time.time() > end:
                raise
            time.sleep(0.02)


def claim(path):
    """Takes a request so no other Blender does; returns the request (dict) or None when it is gone or taken.

    A rename is not exclusive on Windows (two processes can both rename the same file), so the claim is an exclusive
    marker file (O_CREAT | O_EXCL); the request is then read and removed, retrying while another process (a Blender
    peeking at it) has it open. An unreadable request is answered with a failed result."""
    marker = path + ".claim"
    try:
        os.close(os.open(marker, os.O_CREAT | os.O_EXCL | os.O_WRONLY))
    except FileExistsError:
        try:
            if time.time() - os.path.getmtime(marker) > CLAIM_STALE_SECONDS and os.path.isfile(path):
                os.remove(marker)   # its claimant died: the next look takes it
        except OSError:
            pass
        return None
    except OSError:
        return None
    keep_marker = False
    try:
        def read():
            with open(path, encoding="utf-8") as handle:
                return json.load(handle)
        try:
            request = _retry(read)
        except FileNotFoundError:
            return None   # done by another process before this marker was made
        except (OSError, ValueError) as error:
            request_id = os.path.splitext(os.path.basename(path))[0]
            write_result(request_id, {"format": "triaxis_armory_result", "version": 1, "id": request_id, "ok": False,
                                      "summary": "Import failed: the request file is unreadable ({})".format(error),
                                      "messages": [], "saved": False})
            request = None
        try:
            _retry(lambda: os.remove(path))
        except FileNotFoundError:
            pass
        except OSError:
            keep_marker = True   # cannot remove it: the marker keeps every other Blender off it
        return request
    finally:
        if not keep_marker:
            try:
                os.remove(marker)
            except OSError:
                pass


def process(request):
    """Runs one import and writes its result for Unreal. Returns the result."""
    from . import importer
    _STATE["busy"] = True
    beat(force=True)
    try:
        blend_file = importer.native_path(request.get("blend_file") or "")
        request["blend_file"] = blend_file
        if not bpy.data.filepath and blend_file and os.path.isfile(blend_file):
            # The file was made after Unreal started this Blender (an earlier import saved it): import into it, never
            # save an empty file over it.
            importer.open_file(blend_file)
        elif request.get("create") and not bpy.data.filepath:
            importer.start_empty_file()
        result = importer.run(request)
    except Exception as error:  # noqa: BLE001
        traceback.print_exc()
        result = {"format": "triaxis_armory_result", "version": 1, "id": request.get("id"), "ok": False,
                  "summary": "Import failed: {}".format(error), "messages": [traceback.format_exc(limit=3)],
                  "blend_file": bpy.data.filepath, "saved": False}
    finally:
        _STATE["busy"] = False
    if request.get("id"):
        write_result(request["id"], result, request.get("bridge_dir"))
    beat(force=True)
    common.log(result.get("summary", ""))
    for message in result.get("messages", []):
        common.log("  " + message.splitlines()[0] if message else "")
    if not bpy.app.background:
        from . import ui
        ui.after_import(result)
    return result


def _take_requests():
    folder = os.path.join(bridge_dir(), "Requests")
    try:
        names = sorted(n for n in os.listdir(folder) if n.endswith(".json"))
    except OSError:
        return
    me = os.getpid()
    for name in names:
        path = os.path.join(folder, name)
        try:
            with open(path, encoding="utf-8") as handle:
                peek = json.load(handle)
        except (OSError, ValueError):
            continue
        if int(peek.get("target_pid", 0)) != me:
            continue
        request = claim(path)
        if request is not None:
            process(request)


def _tick():
    try:
        beat()
        if not _STATE["busy"]:
            _take_requests()
    except Exception:  # noqa: BLE001  (a timer that raises is unregistered: keep it alive)
        traceback.print_exc()
    return 1.0


def start():
    if _STATE["running"]:
        return
    for sub in ("Blenders", "Requests", "Results", "Exports"):
        os.makedirs(os.path.join(bridge_dir(), sub), exist_ok=True)
    if not bpy.app.timers.is_registered(_tick):
        bpy.app.timers.register(_tick, first_interval=0.5, persistent=True)
    _STATE["running"] = True   # only once the timer that takes requests is on
    beat(force=True)
    from . import sender
    sender.clean_old()
    import atexit
    atexit.register(_drop_beat)


def stop():
    _STATE["running"] = False
    if bpy.app.timers.is_registered(_tick):
        bpy.app.timers.unregister(_tick)
    _drop_beat()


def running():
    return _STATE["running"]


def describe():
    return "Bridge folder: {} (Blender pid {})".format(bridge_dir(), os.getpid())


@bpy.app.handlers.persistent
def on_save_or_load(*_args):
    if _STATE["running"]:
        beat(force=True)   # Unreal learns the new file name at once


def register_handlers():
    for handlers in (bpy.app.handlers.save_post, bpy.app.handlers.load_post):
        if on_save_or_load not in handlers:
            handlers.append(on_save_or_load)


def unregister_handlers():
    for handlers in (bpy.app.handlers.save_post, bpy.app.handlers.load_post):
        while on_save_or_load in handlers:
            handlers.remove(on_save_or_load)
