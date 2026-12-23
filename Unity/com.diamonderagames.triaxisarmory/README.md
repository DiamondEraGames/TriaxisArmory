# TriaxisArmory for Unity

Send your weapons and attachments from Unity to Blender, ready to animate, and bring the result back as a prefab:

- every weapon at the origin, each with its own action in Blender's Action Editor (no keyframes are added);
- attachments sorted by kind around every weapon (scopes above, muzzles in front, and so on), each kind on one shared
  origin point;
- **Unhide All** to see and move everything at once;
- **Assign Rig** puts the weapons in your character's hand: Auto-Rig Pro, Rigify, Mixamo, the Unreal Mannequin
  and other rigs with hand bones;
- **Game View** shows the weapon as the player sees it, at the hip and aimed in;
- **Send to Unity** makes a prefab with the camera, the arms and their animations, the weapons and the attachments, each
  where you see it in Blender, and aiming in already works;
- **Add Weapons from Blender** puts all of that on your own character, without changing how it works.

It uses the same Blender add-on as TriaxisArmory for Unreal Engine 5, so a .blend can take weapons from both. Each project
gets its own weapons back.

Needs Unity 2022.3 or newer and Blender 4.4 or newer (Windows; macOS and Linux work with Blender's own paths).

## Install

Window > Package Manager > **+** > *Add package from git URL...* and paste

```
https://github.com/DiamondEraGames/TriaxisArmory.git?path=Unity/com.diamonderagames.triaxisarmory#v1.4.1
```

Or download `com.diamonderagames.triaxisarmory-1.4.1.tgz` from the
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

- A model or prefab is one item. It comes the way it stands when you drag it into an empty scene, with its root at the
  origin. Everything visible is sent: every enabled mesh, LOD 0 only. Hidden objects and LOD 1 and lower are left out.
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

## Back to Unity: a ready prefab

1. In Blender, with your character in **Assign Rig** and the attachments on the weapon, look at **Game View**: it shows
   what the player sees, at the hip and aimed in.
2. Keep your Unity project open. In **Send to Unity**, click **Send to Unity**. The panel names the project it goes to.
3. Unity makes `Assets/TriaxisArmory/<name>.prefab`, selects it and opens it. Drag it into a scene, press Play, and hold
   the right mouse button to aim.

What is in the prefab:

| Object | What it is |
|---|---|
| Camera | the player's view at the hip, with the same field of view |
| Arms or Body | your character from Blender, skinned, with its materials and an Animator that plays the weapon's animations |
| Weapon | your own model or prefab, on the hand bone, with its attachments on it. With several weapons, one shows and the others are switched off |
| `<weapon>_AimedView` | a switched-off camera on the weapon: the view when aimed in. Move it to change where aiming ends up |
| Weapon Aim (component) | aims in and out. Its key, its time and how much the sight follows the kick are in the Inspector |

Send again after a change in Blender: the same prefab is updated. Things you added to it (lights, scripts, sounds) and the
values you set on Weapon Aim stay.

Weapon Aim needs no code. If you want to drive it from your own scripts:

```csharp
using DiamondEraGames.TriaxisArmory;

var aim = GetComponentInChildren<WeaponAim>();
aim.AimIn();                    // and aim.AimOut(); set Aim Key to None to aim only from code
aim.ShowWeapon("AK47");         // show one weapon and hide the others
aim.Play("AK47_Reload");        // an animation from Blender, on the arms and on the weapon
float t = aim.AimAmount;        // 0 at the hip, 1 aimed in: for your crosshair, spread or mouse speed
```

The aim key works with the old Input Manager and with the Input System package. In an assembly of your own, add
`DiamondEraGames.TriaxisArmory` to its references.

## Add to your own character

Right-click your character's prefab in the Project window (or your character in the scene) > **TriaxisArmory** > **Add
Weapons from Blender...**

- Pick the prefab that Send to Unity made. The window says what it will do before you click **Add to Character**.
- **First person:** the arms from Blender go under your camera, lined up as in Blender. You can hide your old arms.
- **Your own arms or body:** the weapons go into your character's hand, turned to fit that hand's bone.
- Your camera, scripts and Animator stay as they are. *Use Blender's field of view* is ticked for a first-person camera,
  so the arms look as they do in Blender. Untick it to keep your own; aiming then zooms from yours.
- Do it again after a new Send to Unity: it updates. **Remove Weapons from Blender** takes everything away again.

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
- Send to Unity needs a Unity with its window open and the game stopped. If you are playing, stop and send again.
- Built-in, URP and HDRP projects get their own Lit materials. A material that came from your project stays that material.
- A whole body in a third-person pose often holds the sight beside its head: aiming then looks from inside the head, just
  as Blender's Game View shows it. For first person, send arms, or hide the head from the player's camera.
- A `.blend` made with 1.3.2 or older: models that arrived lying on their side stand up the next time you export them.
  Attachments you had turned by hand to make up for it need turning back (**Reset Attachment Places**).
- The bridge folder Unity and Blender share: `%LOCALAPPDATA%\TriaxisArmory\Bridge` on Windows,
  `~/Library/Application Support/TriaxisArmory/Bridge` on macOS, `~/.config/TriaxisArmory/Bridge` on Linux.

## License

The scripts that go into your game (`Runtime/`: Weapon Aim and a marker component) are under the MIT license, so you can
ship them in any game, commercial ones included. The Blender add-on is under the MIT license too. The editor tools are
GPL-3.0-or-later; they never become part of a build. What you make with them is yours. Details: `LICENSE.md`.

Diamond Era Games
