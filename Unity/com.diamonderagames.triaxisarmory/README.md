# TriaxisArmory for Unity

Send your weapons and attachments from Unity to Blender, ready to animate:

- every weapon at the origin, each with its own action in Blender's Action Editor (no keyframes are added);
- attachments sorted by kind around every weapon (scopes above, muzzles in front, and so on), each kind on one shared
  origin point;
- **Unhide All** to see and move everything at once;
- **Assign Rig** puts the weapons in your character's hand: Auto-Rig Pro, Rigify, Mixamo, the Unreal Mannequin
  and other rigs with hand bones;
- **Game View** shows the weapon as the player sees it, at the hip and aimed in.

It uses the same Blender add-on as TriaxisArmory for Unreal Engine 5, so a .blend can take weapons from both. The add-on's
**Send to Unreal** works with Unreal Engine only.

Needs Unity 2022.3 or newer and Blender 4.4 or newer (Windows; macOS and Linux work with Blender's own paths).

## Install

Window > Package Manager > **+** > *Add package from git URL...* and paste

```
https://github.com/DiamondEraGames/TriaxisArmory.git?path=Unity/com.diamonderagames.triaxisarmory#v1.3.2
```

Or download `com.diamonderagames.triaxisarmory-1.3.2.tgz` from the
[Releases](https://github.com/DiamondEraGames/TriaxisArmory/releases) page and use *Add package from tarball...* (or
*Add package from disk...* and pick this folder's `package.json`). Nothing has to be installed in Blender: Unity starts
Blender with the add-on itself.

## Send your weapons

1. In the **Project window**, select your weapon models or prefabs.
2. Right-click > **TriaxisArmory** > **Export Weapons to Blender**.
3. Pick a `.blend` file and click **Import Here**: an existing file gets the weapons added, a new name makes the file.

Blender imports the weapons without a window, saves the file, then opens it. If the file is already open in a Blender
that has TriaxisArmory, the weapons go straight into that Blender.

## Send attachments

Select attachment models, right-click > **TriaxisArmory** and pick their kind. Pick the same `.blend`: every weapon in it
gets a copy of each attachment, placed by kind, far enough from the weapon to click it on its own.

| Command | Where the copies go |
|---|---|
| Export Scopes to Blender | above the weapon, over its sights |
| Export Lasers/Lights to Blender | to the right of the weapon |
| Export Underbarrels to Blender | under the front of the weapon |
| Export Stocks to Blender | behind the weapon |
| Export Grips to Blender | under the back of the weapon |
| Export Muzzles to Blender | in front of the barrel |
| Export Other to Blender | to the left of the weapon |

All attachments of one kind sit inside each other with the same origin point (each model's own origin), so the whole kind
moves onto the weapon in one go. The eye buttons in Blender's panel show one at a time.

Unity menus have no tooltips: **TriaxisArmory > Help...** explains every command, and **Settings...** opens the settings.

## What is sent

- A model or prefab is one item, with its root at the origin (its own scale is kept). Everything visible is sent: every
  enabled mesh, LOD 0 only. Hidden objects and LOD 1 and lower are left out.
- A **skinned** model (SkinnedMeshRenderer) comes with its skeleton and weights, so its bones (magazine, bolt, slide)
  can be animated.
- A weapon **made of parts** (magazine, bolt, trigger as their own objects) gets one bone per part, so the parts can be
  animated too (setting *Weapon Parts As Bones*). Attachments always come as one mesh.
- **Empty child objects** (Muzzle, sight and grip points) come as sockets. A child named *Muzzle* tells TriaxisArmory
  which way the barrel points.
- **Materials**: base color and tint, normal map, metallic/smoothness (Built-in Standard, URP Lit, HDRP Lit mask map),
  emission and transparency, as a Principled BSDF. Textures are copied next to the `.blend`.
- Unity's forward (+Z) becomes Blender's front (-Y), the way Blender's FBX importer does it, so animations exported back
  to Unity as FBX line up.

## In Blender

Open the Sidebar (**N**) > **TriaxisArmory**. Every button has a tooltip; **How It Works** at the bottom of the panel
walks through the steps.

## Settings

Edit > Preferences > **TriaxisArmory** (per user, shared by your projects):

| Setting | What it does |
|---|---|
| Blender Program | The Blender to start. Empty: the one `.blend` files open with, else the newest installed. |
| Open Blender After Export | On: the file opens in Blender after the import. Off: Blender imports in the background. |
| Save Blend After Import | When the file is already open in Blender, save it after the import. |
| Export Textures | Send the textures (off: plain colors only). |
| Max Texture Size | 0 = full size; otherwise PNG/JPG textures larger than this are made smaller for Blender. |
| Weapon Parts As Bones | A weapon of several parts gets one bone per part (off: one joined mesh). |
| Weapon / Attachment Forward Axis | Which way the barrel points. Automatic: a Muzzle child, else the thin end. |
| Keep Export Days | Old exports in the bridge folder are deleted after this many days (`.blend` files are never touched). |

## Good to know

- Send the same models again any time: they update in place; actions, attachment places and the rig stay.
- Meshes Unity does not let scripts read (some imported models): turn on *Read/Write* in the model's import settings.
- The bridge folder Unity and Blender share: `%LOCALAPPDATA%\TriaxisArmory\Bridge` on Windows,
  `~/Library/Application Support/TriaxisArmory/Bridge` on macOS, `~/.config/TriaxisArmory/Bridge` on Linux.

Diamond Era Games
