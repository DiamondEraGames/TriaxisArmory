<p align="center"><img src="docs/images/logo.png" width="520" alt="TriaxisArmory: a rifle and its attachments, for Blender, Unity and Unreal Engine"></p>

# TriaxisArmory

Send weapons and attachments from **Unreal Engine 5** or **Unity** to **Blender**, ready to animate. Then send it all
back as a finished character: a Blueprint in Unreal, a prefab in Unity. No code needed.

- Right-click your weapon meshes > **Export Weapons to Blender**. Each weapon lands at the origin with its own action,
  without keyframes.
- Export attachments the same way: scopes, lasers/lights, underbarrels, stocks, grips, muzzles and anything else.
  Every weapon in the file gets a copy of each one, stacked by kind around it, ready to move into place.
- In Blender, pick a weapon's action (or click it in the list) and that weapon shows, with its attachments.
- **Assign Rig** puts the weapon in your character's right hand. It works with Auto-Rig Pro, Rigify, Mixamo, the
  Unreal Mannequin and any other rig with hand bones. Switch hands at any frame without the weapon jumping.
- **Game View** shows the weapon as the player sees it, at the hip and aimed in through its sights or scope, with a red
  dot in the middle and a camera you can move and key.
- **Send to Unreal** builds a Blueprint and **Send to Unity** a prefab, with the camera, character, animations, weapons
  and attachments in their places and aiming already working. One window then brings it all into the character you
  already have.
- Export again whenever a mesh changes: everything updates in place and your animation, placements and rig setup stay.

<p align="center"><img src="docs/images/unreal-content-browser-menu.png" width="560" alt="The TriaxisArmory menu in Unreal's Content Browser"></p>

## Requirements

| | Version | Tested on |
|---|---|---|
| Unreal Engine | 5.7 or newer (Windows); older 5.x versions are untested | 5.8 (also compiles on 5.7) |
| Unity | 2022.3 or newer (Windows) | 2022.3, 6000.1, 6000.7 |
| Blender | 4.4 or newer | 4.4, 5.0, 5.1 |

You only need one engine. Blender has to be installed, but nothing has to be installed *in* Blender: the engine
starts Blender with the add-on.

## Install

Downloads are on the [Releases](https://github.com/DiamondEraGames/TriaxisArmory/releases) page.

### Unreal Engine

1. Unzip `TriaxisArmory-Unreal-1.4.1.zip` into your project's `Plugins` folder, so you get
   `YourProject/Plugins/TriaxisArmory/TriaxisArmory.uplugin`. Or copy the `Unreal/TriaxisArmory` folder from this
   repository there.
2. Open the project. The release zip includes Windows binaries for Unreal Engine 5.8. For another version, your
   project must be a C++ project, and Unreal compiles the plugin when it opens.
3. Check that **Edit > Plugins > TriaxisArmory** is enabled.

### Unity

Window > Package Manager > **+** > *Add package from git URL...* and paste:

```
https://github.com/DiamondEraGames/TriaxisArmory.git?path=Unity/com.diamonderagames.triaxisarmory#v1.4.1
```

Or download `com.diamonderagames.triaxisarmory-1.4.1.tgz` and use *Add package from tarball...*.

### Blender (optional)

Only needed if you want exports to arrive in a Blender **you** opened (otherwise the engine opens Blender for you).
Either click **Install in This Blender** in the add-on's Setup panel once, or install
`triaxis_armory-1.4.1.zip` with Edit > Preferences > Get Extensions > Install from Disk.

## Quick start

1. **Export weapons.** Select weapon meshes (Unreal: Content Browser; Unity: Project window), right-click >
   **TriaxisArmory > Export Weapons to Blender**, then pick a `.blend` file or type a new name and click **Import Here**.
2. **Blender opens** with each weapon at the origin and the **Action Editor** where the Timeline usually is. Press
   **N** and open the **TriaxisArmory** tab.
3. **Export attachments.** Select attachment meshes > **TriaxisArmory > Export Scopes** (or another kind) > pick the
   same `.blend`. Every weapon gets them, placed around it.
4. **Add a character.** Import or append your character into the `.blend`, click its armature, then **Assign Rig**.
5. **Animate.** One action per weapon: pick another weapon's action in the Action Editor (whatever is selected) to
   animate that one.
6. **Look through the player's eyes.** Move the attachments you want onto the weapon, then switch on **Game View** and
   use **Hip**, **Aimed In** or the slider between them.
7. **Send it back.** With your project open, click **Send to Unreal** or **Send to Unity** (the button names the engine
   your weapons came from). The Blueprint or prefab opens by itself.
8. **Bring it into your own character.** Unreal: right-click that Blueprint > **TriaxisArmory > Add to Character
   Blueprint...** and pick your character. Unity: right-click your character > **TriaxisArmory > Add Weapons from
   Blender...** and pick that prefab.

## Where attachments go

| Kind | Placed |
|---|---|
| Scopes | above the weapon, over its sights |
| Muzzles | in front of the muzzle |
| Underbarrels | under the front half |
| Grips | under the back half |
| Stocks | behind the weapon |
| Lasers / Lights | to the right |
| Other | to the left |

All attachments of one kind sit inside each other with the same origin point. Select them all to move the whole kind onto
the weapon in one go, and use the eye buttons in the panel to see one at a time. The shared point is each mesh's own
origin, so give attachments their pivot where they mount. Copies you move yourself stay where you put them.

## The Blender panel (Sidebar > TriaxisArmory)

| Control | What it does |
|---|---|
| Weapons list | Click a weapon to show it and play its action. Same as picking the action in the Action Editor. |
| Unhide All / Show Active Weapon Only | Show everything at once to move many things, or go back to one weapon. |
| Attachments | The eye buttons switch each attachment (or a whole kind) on or off. **Reset Attachment Places** puts them back. |
| Frame Weapon | Zooms the view onto the shown weapon. |
| Assign Rig | Puts the weapons in the right hand of the selected armature. Your rig itself is not changed. |
| Weapon Follows: Right Hand / Left Hand / Free | Which hand carries the weapon (Free: it moves only with the whole character). Switching never makes it jump. |
| Put Weapon in Hand | Moves the weapon back into the followed hand: grip in the palm, barrel forward. |
| Pose Rig + Weapon Control | Selects the rig and the weapon control together, to pose and key both (press I). |
| Remove Rig | Takes the weapons out of the hand. |
| Game View | Looks through a camera at the character's eyes. **Hip / Aimed In** and the Aim slider move between the two views; distance, height, side and field of view are set for each. |
| Red Dot at the Center | A red dot in the middle of the view, where shots go. Never rendered. |
| Scope Picture | Aimed in through a tube scope: black round a round picture with a cross. |
| Select Camera | Move the camera by hand and key it into the weapon's action. |
| Send to Unreal / Send to Unity | Builds a character Blueprint in your open Unreal project, or a prefab in your open Unity project. |
| All Actions (Action Editor, or Shift+A over it) | Every action of the file in one grid, each weapon's together. |
| Setup > Install in This Blender | Installs the add-on into this Blender so exports reach it next time. |

TriaxisArmory never adds keyframes for you.

## Send to Unreal

Have your Unreal project open with this plugin. Its name and folder show in the **Send to Unreal** panel; with several
projects open, pick one there. Unreal builds this, opens it and shows it in the Content Browser:

```
BP_..._Weapons (Character)
  Capsule
    FirstPersonCamera                    the hip view, with its field of view
      Arms                               your character's mesh and skeleton, playing the weapon's animation
        Rifle                            your project's own weapon mesh, on the hand bone
          Suppressor, Red Dot, ...       your own attachment meshes, where you put them
          Rifle_AimedView                the aimed view
    CharacterMesh0
  WeaponAim                              aiming in, on the right mouse button
```

- Weapons and attachments are your project's own assets, so send to the project they came from. Attachments still
  waiting beside the weapon are left out.
- Send again under the same name to update it: what you added to the Blueprint stays.
- **Add to Character Blueprint...** works on any character: a C++ class, another Blueprint or a template. It only adds
  components; your graphs, input and movement are not touched. One Undo takes it back, and **Remove Weapons from
  Blender** in the same menu does it any time later.
- The weapons can sit in the arms from Blender, in your character's own hand on any skeleton, or on the camera.
- **Weapon Aim** (`BPC_WeaponAim`) is an ordinary Blueprint component with **Aim In**, **Aim Out** and **Show Weapon**
  to call from your own graphs. Your packaged game does not need this plugin.

Every setting is in the [Unreal plugin's guide](Unreal/TriaxisArmory/README.md).

## Send to Unity

Have your Unity project open, with the game stopped. Unity makes `Assets/TriaxisArmory/<name>.prefab`, selects it and
opens it. Drag it into a scene, press Play, and hold the right mouse button to aim.

```
MyCharacter_Weapons                      Weapon Aim (aiming in, on the right mouse button)
  Camera                                 the hip view, with its field of view
    Arms                                 your character, skinned, with an Animator that plays the weapon's animations
      ... hand bone
        Rifle                            your project's own model or prefab
          Suppressor, Red Dot, ...       your own attachments, where you put them
          Rifle_AimedView                the aimed view
```

- Send again under the same name to update it: what you added to the prefab stays.
- **Add Weapons from Blender...** works on any character, as a prefab or in the scene. Your camera, scripts and Animator
  stay as they are, and **Remove Weapons from Blender** takes everything away again.
- Works in Built-in, URP and HDRP projects, with the old Input Manager and with the Input System package.
- **Weapon Aim** is an ordinary component with `AimIn()`, `AimOut()`, `ShowWeapon()` and `Play()` for your own scripts.
  It is the only script of this package that goes into your game, and it is under the MIT license.

Every setting is in the [Unity package's guide](Unity/com.diamonderagames.triaxisarmory/README.md).

## Supported characters

Auto-Rig Pro (including Quick Rig and its game-engine exports), Rigify, Mixamo (any `mixamorig` prefix, or none),
the Unreal Mannequin, Unity Humanoid, 3ds Max Biped, Maya HumanIK, Character Creator, Daz, and any armature whose
hand bones are named like hands (`hand_r`, `RightHand`, `R_Hand`, ...). FBX and glTF imports work as they come, Y-up
rotation and 0.01 scale included. If the hand bones have unusual names, the Rig panel lets you pick them.

## Tips

- **Grip socket.** Give a weapon a socket named `Grip` at its pistol grip and that point goes into the palm. Without
  one, the weapon's origin does.
- **Muzzle socket.** A socket named `Muzzle` tells TriaxisArmory which way the barrel points. Without one it uses the
  thin end of the gun.
- **Sight sockets.** `sight_rear` and `sight_front`, or one socket named `Aim`, `ADS` or `Sight`, tell Game View where
  the eye looks when aimed in. A scope on the weapon is found without any.
- **File open in another Blender.** If the `.blend` is open in a Blender that isn't running TriaxisArmory, you're asked
  to save and close it first, because that Blender would overwrite the import when it saves.
- **Logs.** Unreal: Output Log, category `LogTriaxisArmory`. Unity: the Console. Blender: the system console.
- Files are exchanged through `%LOCALAPPDATA%\TriaxisArmory\Bridge` (exports, requests, results, a texture cache).

## Settings

Unreal: **Edit > Editor Preferences > Plugins > TriaxisArmory**. Unity: **Edit > Preferences > TriaxisArmory**.

| Setting | Default | Meaning |
|---|---|---|
| Blender program | auto | Empty: the Blender that opens `.blend` files, else the newest installed (4.4+) |
| Open Blender After Export | on | Open the `.blend` in Blender when the import is done |
| Save Blend After Import | on | A Blender that already had the file open saves after importing |
| Export Textures | on | Send the materials' textures |
| Max Texture Size | 0 | 0 = full size |
| Include Glass Parts (Unreal) | on | `<weapon>_Glass` / `_Lens` meshes ride along with their weapon |
| Weapon Parts as Bones (Unity) | on | A weapon made of several objects gets one bone per part |
| Weapon / Attachment Forward Axis | Automatic | Override which way meshes point |
| Keep Export Days | 3 | Old export folders are cleaned up |

## Repository

| Folder | Contents |
|---|---|
| `Unreal/TriaxisArmory` | The Unreal Engine editor plugin (C++, engine modules only) with the add-on in `Resources/Blender` |
| `Unity/com.diamonderagames.triaxisarmory` | The Unity package: editor tools, the add-on in `Blender~`, and in `Runtime` the MIT-licensed scripts that go into your game |
| `Unity/CoreTests` | .NET tests of the Unity package's engine-free core (`dotnet run -c Release -- --addon <folder> --out <folder> --blender <blender.exe>`) |
| `Blender/triaxis_armory` | The Blender add-on, the master copy, MIT-licensed (`Blender/tests` holds its headless test) |

The add-on in `Unreal/` and `Unity/` is a copy of `Blender/triaxis_armory`. Change it there and copy it over.

Run the Blender test headless:
`blender -b --factory-startup --python Blender/tests/test_triaxis_armory.py -- --addon Unreal/TriaxisArmory/Resources/Blender --out <folder>`.
The Unreal tests are under **TriaxisArmory** in the Session Frontend.

## License

Copyright Diamond Era Games.

- The Blender add-on, every copy of it here and in the downloads since 1.4.0: [MIT](Blender/triaxis_armory/LICENSE).
- The Unity scripts that go into your game (Weapon Aim, in
  [`Unity/com.diamonderagames.triaxisarmory/Runtime`](Unity/com.diamonderagames.triaxisarmory/Runtime)):
  [MIT](Unity/com.diamonderagames.triaxisarmory/Runtime/LICENSE.md), so you can ship them in any game, commercial ones
  included.
- The Unreal plugin and the Unity editor tools: [GPL-3.0-or-later](LICENSE). They never become part of a built game.
- What you make with TriaxisArmory is yours: `.blend` files, Blueprints (Weapon Aim included), prefabs, animations and
  materials.
