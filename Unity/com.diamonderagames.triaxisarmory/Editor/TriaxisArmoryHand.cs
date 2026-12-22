// TriaxisArmory for Unity - Diamond Era Games
// Hands of any skeleton: the hand by its name, and a frame measured from its fingers, so that a weapon held in one hand is
// held the same way in another character's hand, whatever the axes of its bones.

using System;
using System.Collections.Generic;
using System.Linq;
using System.Text.RegularExpressions;
using UnityEngine;

namespace DiamondEraGames.TriaxisArmory
{
    internal struct HandFrame
    {
        /// <summary>In the world: Z from the wrist to the knuckles, X from the index to the little finger.</summary>
        public Vector3 Wrist;
        public Quaternion Rotation;
        /// <summary>Wrist to knuckles, metres.</summary>
        public float Length;

        public Matrix4x4 Matrix => Matrix4x4.TRS(Wrist, Rotation, Vector3.one);
    }

    internal static class TriaxisArmoryHand
    {
        /// <summary>"mixamorig:RightHand" -> mixamorig, right, hand; "hand_r", "R_Hand", "Bip001 R Hand" -> .., r, hand</summary>
        internal static List<string> Words(string name)
        {
            var result = new List<string>();
            string word = "";
            void Flush()
            {
                if (word.Length > 0) result.Add(word.ToLowerInvariant());
                word = "";
            }
            for (int i = 0; i < name.Length; i++)
            {
                char c = name[i];
                if (!char.IsLetterOrDigit(c))
                {
                    Flush();
                    continue;
                }
                if (char.IsUpper(c) && i > 0 && (char.IsLower(name[i - 1]) || char.IsDigit(name[i - 1]) ||
                                                char.IsUpper(name[i - 1]) && i + 1 < name.Length && char.IsLower(name[i + 1])))
                    Flush();
                word += c;
            }
            Flush();
            return result;
        }

        static readonly string[] Others =
        {
            "thumb", "index", "mid", "ring", "pinky", "little", "finger", "meta", "carpal", "twist", "ik", "fk", "pole", "target",
            "end", "nub", "tip", "socket", "attach", "prop", "weapon", "gun", "grip", "ctrl", "ref",
        };

        /// <summary>The right (or left) hand among these bones, by its name; null when there is none.</summary>
        internal static Transform FindByName(IEnumerable<Transform> bones, bool right)
        {
            string[] sides = right ? new[] { "r", "right", "rt" } : new[] { "l", "left", "lf", "lt" };
            Transform best = null;
            int bestScore = int.MaxValue;
            foreach (var bone in bones)
            {
                if (bone == null) continue;
                var words = Words(bone.name);
                if (!words.Contains("hand") || !words.Exists(w => sides.Contains(w))) continue;
                if (words.Exists(w => Others.Any(o => w.StartsWith(o, StringComparison.Ordinal)))) continue;
                int score = words.Count * 100 + bone.name.Length;
                if (score >= bestScore) continue;
                best = bone;
                bestScore = score;
            }
            return best;
        }

        /// <summary>The right hand a skeleton's Animator knows (a Humanoid's own mapping), else by the names of its bones.</summary>
        internal static Transform Find(Animator animator, IEnumerable<Transform> bones)
        {
            var list = bones.Where(b => b != null).ToList();
            if (animator != null && animator.avatar != null && animator.avatar.isHuman)
            {
                string name = animator.avatar.humanDescription.human.FirstOrDefault(h => h.humanName == "RightHand").boneName;
                var mapped = string.IsNullOrEmpty(name) ? null : animator.GetComponentsInChildren<Transform>(true).FirstOrDefault(t => t.name == name);
                if (mapped != null) return mapped;
            }
            return FindByName(list, true);
        }

        static readonly Regex Knuckle = new Regex("(index|middle|ring|pinky|little)[^a-z0-9]*(?:proximal|0?1(?![0-9]))", RegexOptions.CultureInvariant);
        static readonly string[] Order = { "index", "middle", "ring", "pinky", "little" };

        internal static bool Measure(Transform hand, out HandFrame frame)
        {
            frame = default;
            if (hand == null) return false;
            var fingers = new Dictionary<string, Vector3>();
            var unnamed = new List<Vector3>();
            foreach (var bone in hand.GetComponentsInChildren<Transform>(true))
            {
                if (bone == hand || bone.GetComponentInParent<TriaxisArmoryPart>(true) is TriaxisArmoryPart part && part.role != PartRole.Arms &&
                    part.role != PartRole.Character && part.role != PartRole.Prefab && part.transform.IsChildOf(hand)) continue;
                string name = bone.name.ToLowerInvariant().Replace("righthand", "").Replace("lefthand", "");
                if (name.Contains("base") || name.Contains("meta") || name.Contains("palm") || name.Contains("carpal") || name.Contains("offset")) continue;
                var match = Knuckle.Match(name);
                if (match.Success)
                {
                    if (!fingers.ContainsKey(match.Groups[1].Value)) fingers[match.Groups[1].Value] = bone.position;
                }
                else if (bone.parent == hand && bone.GetComponent<Renderer>() == null)
                {
                    string[] helpers = { "thumb", "twist", "ik", "weapon", "gun", "prop", "socket", "attach", "grip", "hold" };
                    if (!Words(bone.name).Exists(w => helpers.Any(h => w.StartsWith(h, StringComparison.Ordinal)))) unnamed.Add(bone.position);
                }
            }
            Vector3 first, last, mean = Vector3.zero;
            if (fingers.Count >= 2)
            {
                var there = Order.Where(fingers.ContainsKey).Select(f => fingers[f]).ToList();
                first = there[0];
                last = there[there.Count - 1];
                foreach (var at in there) mean += at / there.Count;
            }
            else if (unnamed.Count >= 3)
            {
                first = unnamed[0];
                last = unnamed[unnamed.Count - 1];
                foreach (var at in unnamed) mean += at / unnamed.Count;
            }
            else return false;
            Vector3 along = mean - hand.position;
            frame.Length = along.magnitude;
            Vector3 ahead = along.normalized;
            Vector3 across = (last - first) - ahead * Vector3.Dot(last - first, ahead);
            if (frame.Length < 0.005f || across.magnitude < 0.005f) return false;
            frame.Wrist = hand.position;
            frame.Rotation = Quaternion.LookRotation(ahead, Vector3.Cross(ahead, across));   // X = across
            return true;
        }

        /// <summary>A thing held in one hand (its place in the world), held the same way in another.</summary>
        internal static bool ToOtherHand(Transform from, Transform to, ref Pose world)
        {
            if (!Measure(from, out HandFrame before) || !Measure(to, out HandFrame after))
            {
                // No fingers to measure: only the same bone holds it the same way.
                world = Moved(world, from, to);
                return from.name == to.name;
            }
            Vector3 scale = world.Scale;
            var inHand = Pose.Of(before.Matrix.inverse * world.Rigid);
            inHand.Position *= Mathf.Clamp(after.Length / before.Length, 0.4f, 2.5f);
            world = Pose.Of(after.Matrix * inHand.Rigid);
            world.Scale = scale;
            return true;
        }

        static Pose Moved(Pose world, Transform from, Transform to)
        {
            Quaternion turn = to.rotation * Quaternion.Inverse(from.rotation);
            world.Position = to.position + turn * (world.Position - from.position);
            world.Rotation = turn * world.Rotation;
            return world;
        }

        /// <summary>Where a hand holds a weapon that no hand holds in Blender: the grip in the palm, the barrel along the hand.</summary>
        internal static bool GripInHand(TriaxisArmoryPart weapon, Transform hand, ref Pose world)
        {
            if (!Measure(hand, out HandFrame frame)) return false;
            // In the hand the barrel goes to the knuckles and the weapon's top to the index finger's side.
            Quaternion held = frame.Rotation * Quaternion.LookRotation(Vector3.forward, Vector3.left);
            Quaternion own = Quaternion.LookRotation(weapon.forward, weapon.up);
            Quaternion rotation = held * Quaternion.Inverse(own);
            Vector3 palm = frame.Wrist + frame.Rotation * Vector3.forward * (frame.Length * 0.5f);
            world.Rotation = rotation;
            world.Position = palm - rotation * Vector3.Scale(weapon.grip, world.Scale);
            return true;
        }
    }
}
