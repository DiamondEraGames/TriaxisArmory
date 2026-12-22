// TriaxisArmory for Unity - Diamond Era Games
// SPDX-License-Identifier: MIT (see LICENSE.md in this folder)
// Marks an object that came from Blender, so that sending again updates it instead of adding a second one, and Remove
// Weapons from Blender knows what to take out. It does nothing in the game.

using System;
using System.Collections.Generic;
using UnityEngine;
using UnityEngine.Rendering;

namespace DiamondEraGames.TriaxisArmory
{
    public enum PartRole
    {
        /// <summary>The root of a prefab that Send to Unity made.</summary>
        Prefab = 0,
        Camera = 1,
        /// <summary>The arms or the whole body: the skeleton with its mesh and Animator.</summary>
        Arms = 2,
        Weapon = 3,
        Attachment = 4,
        /// <summary>A switched-off camera on a weapon: the view when aimed in.</summary>
        AimedView = 5,
        /// <summary>The root of your own character that got weapons from Blender.</summary>
        Character = 6,
    }

    [AddComponentMenu("")]
    [DisallowMultipleComponent]
    public sealed class TriaxisArmoryPart : MonoBehaviour
    {
        [Serializable]
        public struct HiddenRenderer
        {
            public Renderer renderer;
            public bool wasEnabled;
            public ShadowCastingMode shadows;
        }

        public PartRole role;
        /// <summary>The same thing sent again has the same key.</summary>
        public string key = "";
        /// <summary>The asset it shows (as Blender knows it).</summary>
        public string asset = "";

        /// <summary>Weapon: the state its arms play, where the arms are with it, and its grip in its own space.</summary>
        public string animationState = "";
        public Vector3 armsPosition;
        public Quaternion armsRotation = Quaternion.identity;
        public Vector3 grip;
        public Vector3 forward = Vector3.forward;
        public Vector3 up = Vector3.up;

        /// <summary>Arms, weapon: the Animator Controller TriaxisArmory gave it (another one is yours and stays).</summary>
        public RuntimeAnimatorController controller;
        /// <summary>Arms: the materials' names as sent, slot by slot.</summary>
        public List<string> materials = new List<string>();

        /// <summary>Character: what Add to Character changed on your own objects, so that Remove puts it back.</summary>
        public Camera changedCamera;
        public float fieldOfView;
        public float nearClip;
        public List<HiddenRenderer> hidden = new List<HiddenRenderer>();
        public Animator keptAnimating;
        public AnimatorCullingMode culling;
    }
}
