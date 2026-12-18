# TriaxisArmory

Send weapons and attachments from Unreal Engine 5 to Blender, ready to animate on an Auto-Rig Pro, Rigify, Mixamo
or any other character with hand bones. A Unity version (the package `com.diamonderagames.triaxisarmory`) uses
the same Blender add-on.

- **Unreal side:** an editor plugin. Right-click meshes in the Content Browser > **TriaxisArmory**.
- **Blender side:** an add-on (in `Resources/Blender`). Unreal loads it for you; nothing to install.
- Unreal Engine 5 (built and tested on 5.8). Blender 4.4 or newer (tested on 4.4, 5.0 and 5.1). Windows (the add-on
  also finds the bridge folder on macOS and Linux).

## 1. Send weapons to Blender

1. In the Content Browser, select your weapon meshes (skeletal or static).
2. Right-click > **TriaxisArmory** > **Export Weapons to Blender**.
3. A file window opens. Pick the `.blend` file to put them in, or type a new name. The button says **Import Here**.
   Nothing is ever replaced: an existing file gets the weapons added.
4. A notification says what was sent, and later what Blender imported.
   - If that `.blend` is already open in a Blender running TriaxisArmory, it imports there and then.
   - Otherwise Blender imports and saves without a window, then opens the file for you.
     (Editor Preferences > Plugins > TriaxisArmory > *Open Blender After Export* turns that last step off.)

In Blender, every weapon sits at the world origin, and every weapon has its **own action** named after it. A new
file opens with the **Action Editor** where Blender's Timeline usually is. Pick a weapon's action there, whatever is
selected (or click the weapon in the panel's list), and that weapon shows while the others hide. No keyframes are
added for you. Duplicating an action (for a reload, an idle...) keeps the weapon: a
copy of "AKM" shows the AKM.

Weapons with bones arrive as an armature with the mesh skinned to it (the Unreal skeleton, so the magazine, bolt and
other parts can be animated). Their sockets (Muzzle, sights, grips...) arrive as small arrows; **Show Sockets** in
the panel shows them. Materials arrive with their textures; the texture files are copied next to the `.blend` in a
`<file>_textures` folder.

## 2. Send attachments to Blender

1. Select the attachment meshes in the Content Browser.
2. Right-click > **TriaxisArmory** > pick the kind:

| Menu entry | Where the attachments go on every weapon |
|---|---|
| Export Scopes to Blender | above the weapon, over its sights |
| Export Lasers/Lights to Blender | to the right of the weapon |
| Export Underbarrels to Blender | under the front of the weapon |
| Export Stocks to Blender | behind the weapon |
| Export Grips to Blender | under the back of the weapon |
| Export Muzzles to Blender | in front of the muzzle, on the barrel's line |
| Export Other to Blender | to the left of the weapon |

3. Pick the same `.blend` as your weapons.

Every weapon in the file gets its own copy of each attachment (they share one mesh, so editing the mesh edits them
all), turned to face the way the weapon faces and placed far enough from it to click without catching the weapon.
Several attachments of one kind are lined up side by side. Move each one onto its weapon by hand; your placements
stay when you export again. The copies hang on their weapon, so they follow it when it moves.

Weapons exported later get every attachment already in the file.

## 3. The panel (3D View > Sidebar (N) > TriaxisArmory)

| Control | What it does |
|---|---|
| Weapons list | Click a weapon to show it and put its action on (the rig's) Action Editor. The eye marks the shown weapon. |
| Frame (magnifier) | Zooms the 3D View onto the shown weapon. |
| Select (arrow) | Selects the shown weapon. |
| **Unhide All** | Shows every weapon and every attachment at once, so you can select many and move them together. |
| **Show Active Weapon Only** | Goes back: only the weapon whose action is on, with its switched-on attachments. |
| Show Sockets | Shows the weapons' Unreal sockets as small arrows. |
| Attachments > eye buttons | Switch one attachment on or off on the shown weapon. The two buttons in each kind's header switch the whole kind. |
| Attachments > name | Selects that attachment. |
| Reset Attachment Places | Puts the shown weapon's attachments back in their automatic places (Ctrl+Z brings your moves back). |
| **Assign Rig** | Puts the weapons in the right hand of the character armature you selected. |
| Right Hand / Left Hand / Root | The rig bones the weapon follows (found for you; change them if your rig names them differently). |
| Weapon Follows: Right Hand / Left Hand / Free | Which hand carries the weapon. Free: it stays where you put it and moves only with the whole character. Switching never makes the weapon jump. |
| Put Weapon in Hand | Moves the weapon into the followed hand again: grip in the palm, barrel along the character's front. |
| Select Weapon Control | Selects the weapon control (the yellow rings) in Pose Mode: move or rotate it to move the weapon, press I to key it. |
| Pose Rig + Weapon Control | Selects the rig and the weapon control together in Pose Mode, to key hands and weapon in one go. |
| Remove Rig | Takes the weapons out of the hand (back to the origin). The rig and its actions stay as they are. |
| How It Works | These steps, in short. |
| Setup > Install in This Blender | Keeps TriaxisArmory in a Blender you start yourself, so Unreal can send imports to it too. |

Every button explains itself in its tooltip.

## 4. Animating with a character

1. Import or append your character (mesh and rig) into the `.blend`: Auto-Rig Pro (also Quick Rig and ARP's
   game-engine exports), Rigify (the generated rig, not the metarig), the Unreal Mannequin, Mixamo, Unity Humanoid,
   Biped, HumanIK, Character Creator, Daz, or any armature with hand bones; FBX and glTF imports work as they come (no
   need to apply their rotation or scale first).
2. Click the rig's armature, then **Assign Rig**. The weapon goes into the right hand, grip in the palm, barrel along
   the character's front. The rig itself is not changed: the weapon hangs on its own small armature
   (*TA_WeaponControl*) that follows the hand. If the hand bones have unusual names, the Rig panel asks you to pick
   them; the weapon goes into the hand as soon as you do. A linked character needs a library override first (Object >
   Library Override > Make > Selected & Content).
3. The rig now plays the shown weapon's action. One action is one clip for everything: the rig, the weapon control and
   the weapon's own bones each keep their keys in it (Blender 4.4+ "slotted actions").
4. Pick another weapon's action in the Action Editor, or click it in the list, to animate that weapon.

To key the weapon itself (a tilt during a reload, a mag flip), use **Pose Rig + Weapon Control**, pose, press I.

## 5. Settings (Unreal: Editor Preferences > Plugins > TriaxisArmory)

| Setting | Default | Meaning |
|---|---|---|
| Blender Executable | empty | Empty: the Blender that opens `.blend` files on this PC (unless it is older than 4.4 and a newer one is installed), else the newest installed one |
| Open Blender After Export | on | Open the `.blend` in Blender once the import is saved |
| Save Blend After Import | on | A Blender that already had the file open saves after importing (background imports always save) |
| Export Textures | on | Send the materials' textures |
| Max Texture Size | 0 | 0 sends textures at full size |
| Include Glass Parts | on | `<weapon>_Glass` and `<weapon>_Lens` meshes next to a weapon come along and ride on it |
| Weapon Forward Axis | Automatic | Which way weapons point: their Muzzle socket, else the thin end of the gun |
| Attachment Forward Axis | Automatic | Which way attachments point: their longest side |
| Keep Export Days | 3 | Old export folders are cleaned up when the editor starts |

## 6. Good to know

- Export the same assets again any time: weapons and attachments update in place; actions, placements, toggles and
  your rig setup stay. A mesh that did not change in Unreal is left exactly as it is in Blender.
- If the `.blend` is open in a Blender that is *not* running TriaxisArmory, Unreal asks you to save and close it first
  (that Blender would not see the import, and its next save would undo it): **Try Again** once it is closed. Click
  **Install in This Blender** in its Setup panel once and it never needs closing again.
- Export again while an earlier export is still importing into the same file: the second waits for the first.
- Weapons without a socket named `Grip` at the pistol grip go into the hand by their origin (the message says so).
- Files go through `%LOCALAPPDATA%\TriaxisArmory\Bridge` (exports, requests, results, a texture cache).
- Unreal's Output Log (category `LogTriaxisArmory`) and Blender's system console say what happened in detail.

## 7. Installing the Blender add-on yourself (optional)

Unreal loads the add-on into every Blender it starts. To have it in Blenders you start yourself: in a Blender Unreal
opened, Sidebar > TriaxisArmory > Setup > **Install in This Blender**; or zip the `Resources/Blender/triaxis_armory`
folder and use Edit > Preferences > Add-ons > Install from Disk.
