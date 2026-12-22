<p align="center"><img src="docs/images/logo.png" width="520" alt="TriaxisArmory: a rifle and its attachments, for Blender, Unity and Unreal Engine"></p>

# TriaxisArmory

Send weapons and attachments from **Unreal Engine 5** or **Unity** to **Blender**, ready to animate. Then send it all
back to Unreal as a finished character Blueprint. No C++ needed.

- Right-click your weapon meshes > **Export Weapons to Blender**. Each weapon lands at the origin with its own action,
  without keyframes.
- Export attachments the same way: scopes, lasers/lights, underbarrels, stocks, grips, muzzles and anything else.
  Every weapon in the file gets a copy of each one, stacked by kind around it, ready to move into place.
- In Blender, pick a weapon's action (or click it in the list) and that weapon shows, with its attachments.
- **Assign Rig** puts the weapon in your character's right hand. It works with Auto-Rig Pro, Rigify, Mixamo, the
  Unreal Mannequin and any other rig with hand bones. Switch hands at any frame without the weapon jumping.
- **Game View** shows the weapon as the player sees it, at the hip and aimed in through its sights or scope, with a red
  dot in the middle and a camera you can move and key.
- **Send to Unreal** builds a Blueprint with the camera, character, weapons and attachments in their places, and
  **Add to Character Blueprint** brings them into the character you already have.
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

1. Unzip `TriaxisArmory-Unreal-1.3.2.zip` into your project's `Plugins` folder, so you get
   `YourProject/Plugins/TriaxisArmory/TriaxisArmory.uplugin`. Or copy the `Unreal/TriaxisArmory` folder from this
   repository there.
2. Open the project. The release zip includes Windows binaries for Unreal Engine 5.8. For another version, your
   project must be a C++ project, and Unreal compiles the plugin when it opens.
3. Check that **Edit > Plugins > TriaxisArmory** is enabled.

### Unity

Window > Package Manager > **+** > *Add package from git URL...* and paste:

```
https://github.com/DiamondEraGames/TriaxisArmory.git?path=Unity/com.diamonderagames.triaxisarmory#v1.3.2
```

Or download `com.diamonderagames.triaxisarmory-1.3.2.tgz` and use *Add package from tarball...*.

### Blender (optional)

Only needed if you want exports to arrive in a Blender **you** opened (otherwise the engine opens Blender for you).
Either click **Install in This Blender** in the add-on's Setup panel once, or install
`triaxis_armory-1.3.2.zip` with Edit > Preferences > Get Extensions > Install from Disk.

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
7. **Send to Unreal** (Unreal only). With your project open, click **Send to Unreal**. The Blueprint opens in Unreal by
   itself.
8. **Bring it into your own character.** Right-click that Blueprint > **TriaxisArmory > Add to Character Blueprint...**
   and pick your character.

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
| Send to Unreal | Builds a character Blueprint in your open Unreal project. |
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
| `Unity/com.diamonderagames.triaxisarmory` | The Unity editor package with the add-on in `Blender~` |
| `Unity/CoreTests` | .NET tests of the Unity package's engine-free core (`dotnet run -c Release -- --addon <folder> --out <folder> --blender <blender.exe>`) |
| `Blender/triaxis_armory` | The Blender add-on, the master copy (`Blender/tests` holds its headless test) |

The add-on in `Unreal/` and `Unity/` is a copy of `Blender/triaxis_armory`. Change it there and copy it over.

Run the Blender test headless:
`blender -b --factory-startup --python Blender/tests/test_triaxis_armory.py -- --addon Unreal/TriaxisArmory/Resources/Blender --out <folder>`.
The Unreal tests are under **TriaxisArmory** in the Session Frontend.

## License

[GPL-3.0-or-later](LICENSE). Copyright Diamond Era Games.
