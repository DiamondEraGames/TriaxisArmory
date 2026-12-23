// TriaxisArmory for Unity - Diamond Era Games
// SPDX-License-Identifier: MIT (see LICENSE.md in this folder)
// Aims the weapon the character holds: the sight comes to the camera while the aim key is held, or between AimIn() and
// AimOut(). Send to Unity and Add to Character set it up; it runs after your own scripts and at the hip it touches nothing.

using System;
using System.Collections.Generic;
using UnityEngine;
#if TRIAXIS_ARMORY_INPUT_SYSTEM && ENABLE_INPUT_SYSTEM
using UnityEngine.InputSystem;
#endif

namespace DiamondEraGames.TriaxisArmory
{
    [AddComponentMenu("TriaxisArmory/Weapon Aim")]
    [DisallowMultipleComponent]
    [DefaultExecutionOrder(5000)]
    public sealed class WeaponAim : MonoBehaviour
    {
        [Serializable]
        public sealed class Weapon
        {
            [Tooltip("The weapon's object. Its attachments hang on it, so they show and hide with it.")]
            public GameObject weapon;
            [Tooltip("The view when aimed in: a switched-off camera on the weapon. Move it, or change its field of view, to change the aimed view.")]
            public Camera aimedView;
            [Tooltip("The Animator state the arms play when this weapon shows (and the weapon's own Animator, when it has one).")]
            public string animation = "";
            [Tooltip("The Animator Controller of that state, when your weapons came from different files.")]
            public RuntimeAnimatorController controller;
            [Tooltip("On: the arms go to the place below when this weapon shows.")]
            public bool placesArms;
            public Vector3 armsPosition;
            public Quaternion armsRotation = Quaternion.identity;
        }

        [Tooltip("The camera it aims with. Empty: the character's first camera, else the main camera.")]
        public Camera view;
        [Tooltip("Held down, it aims. Set it to None to aim only from your own script: AimIn() and AimOut().")]
        public KeyCode aimKey = KeyCode.Mouse1;
        [Tooltip("Seconds to aim in, and to come back out.")]
        [Min(0f)] public float aimTime = 0.2f;
        [Tooltip("Aiming only changes the camera's field of view: nothing moves. For cameras behind the character.")]
        public bool zoomOnly;
        [Tooltip("On: the camera goes to the weapon's sight (full bodies). Off: the arms bring the sight to the camera.")]
        public bool moveCamera;
        [Tooltip("How quickly the aimed sight comes back to the middle of the screen when the arms' animation moves it. " +
                 "Lower: more of a shot's kick shows. 0: it never leaves the middle.")]
        [Min(0f)] public float sightFollow = 20f;
        [Tooltip("What aiming moves: the arms. Empty: the weapon itself.")]
        public Transform arms;
        [Tooltip("The Animator that plays the weapon's animation when the weapon shows.")]
        public Animator armsAnimator;
        [Tooltip("The weapons. The one whose object is active is the one in the hands.")]
        public List<Weapon> weapons = new List<Weapon>();

        const float NearbyMetres = 0.03f, NearbyDegrees = 12f, RestSeconds = 1f;

        /// <summary>0 at the hip, 1 aimed in. Read it for your crosshair, spread or mouse sensitivity.</summary>
        public float AimAmount { get; private set; }
        /// <summary>AimIn() was called, and AimOut() not yet.</summary>
        public bool Aiming { get; private set; }
        /// <summary>The weapon in the hands, or null.</summary>
        public Weapon Current => Find();

        Weapon shown;
        bool active, turnedByOthers;
        Home movedHome, cameraHome;
        float hipFieldOfView, leftFieldOfView;
        Vector3 sightPosition, sightHomePosition, restPosition;
        Quaternion sightRotation = Quaternion.identity, sightHomeRotation = Quaternion.identity, restRotation = Quaternion.identity;
        float restTime;

        /// <summary>Aims in until AimOut() is called (for your own input).</summary>
        public void AimIn() => Aiming = true;

        /// <summary>Ends AimIn().</summary>
        public void AimOut() => Aiming = false;

        /// <summary>Shows one weapon (by its object's name) and hides the others.</summary>
        public void ShowWeapon(string weaponName) =>
            ShowWeapon(weapons.FindIndex(w => w.weapon != null && w.weapon.name == weaponName));

        /// <summary>Shows one weapon (by its place in the list) and hides the others.</summary>
        public void ShowWeapon(int index)
        {
            if (index < 0 || index >= weapons.Count || weapons[index].weapon == null) return;
            StopAim();
            for (int i = 0; i < weapons.Count; i++)
                if (weapons[i].weapon != null) weapons[i].weapon.SetActive(i == index);
            shown = weapons[index];
            Present(shown);
        }

        /// <summary>Plays an animation from Blender (AK47_Reload) on the arms and on the weapon in them.</summary>
        public void Play(string animationName)
        {
            PlayOn(armsAnimator, animationName);
            var weapon = Find();
            if (weapon != null) PlayOn(weapon.weapon.GetComponent<Animator>(), animationName);
        }

        static void PlayOn(Animator animator, string state)
        {
            if (animator == null || string.IsNullOrEmpty(state) || !animator.isActiveAndEnabled || animator.runtimeAnimatorController == null) return;
            int hash = Animator.StringToHash(state);
            if (animator.HasState(0, hash)) animator.Play(hash, 0, 0f);
        }

        Weapon Find()
        {
            foreach (var weapon in weapons)
                if (weapon != null && weapon.weapon != null && weapon.weapon.activeInHierarchy) return weapon;
            return null;
        }

        void Present(Weapon weapon)
        {
            if (weapon == null) return;
            if (weapon.placesArms && arms != null)
            {
                arms.localPosition = weapon.armsPosition;
                arms.localRotation = weapon.armsRotation;
            }
            // Weapons from different files bring their own controllers. A controller of yours on the arms stays.
            if (armsAnimator != null && weapon.controller != null && armsAnimator.runtimeAnimatorController != weapon.controller &&
                weapons.Exists(w => w.controller != null && w.controller == armsAnimator.runtimeAnimatorController))
                armsAnimator.runtimeAnimatorController = weapon.controller;
            Play(weapon.animation);
        }

        void OnEnable() => shown = Find();

        void OnDisable()
        {
            StopAim();
            Aiming = false;
        }

        void LateUpdate() => Step(Time.deltaTime, Aiming || IsDown(aimKey));

        /// <summary>One frame: after the animation and your scripts, before the camera draws.</summary>
        internal void Step(float deltaTime, bool wants)
        {
            var now = Find();
            if (now != shown)   // your script switched the weapon by its object: the arms follow
            {
                StopAim();
                shown = now;
                Present(now);
            }
            wants = wants && now != null && now.aimedView != null && FindView() != null;
            if (!wants && !active) return;
            if (!active) Begin();
            if (!active) return;
            AimAmount = Mathf.MoveTowards(AimAmount, wants ? 1f : 0f, deltaTime / Mathf.Max(0.001f, aimTime));
            Apply(deltaTime, wants);
            if (!wants && AimAmount <= 0f) active = false;
        }

        Camera FindView()
        {
            if (view != null) return view;
            foreach (var camera in GetComponentsInChildren<Camera>())
                if (camera.enabled) return view = camera;
            return view = Camera.main;
        }

        Transform Moved => arms != null ? arms : shown.weapon.transform;

        void Begin()
        {
            active = true;
            hipFieldOfView = leftFieldOfView = view.fieldOfView;
            movedHome = new Home(Moved);
            cameraHome = new Home(view.transform);
            ReadSight(out sightPosition, out sightRotation);
            sightHomePosition = restPosition = sightPosition;
            sightHomeRotation = restRotation = sightRotation;
            restTime = 0f;
        }

        void StopAim()
        {
            if (active && shown != null && shown.weapon != null && shown.aimedView != null && view != null)
            {
                AimAmount = 0f;
                Apply(0f, false);
            }
            AimAmount = 0f;
            active = false;
        }

        static float Ease(float t) => t < 0.5f ? 2f * t * t : 1f - 2f * (1f - t) * (1f - t);

        void Apply(float deltaTime, bool wants)
        {
            float blend = Ease(AimAmount);
            if (!view.fieldOfView.Equals(leftFieldOfView)) hipFieldOfView = view.fieldOfView;   // your script zoomed: from there
            view.fieldOfView = Mathf.Lerp(hipFieldOfView, shown.aimedView.fieldOfView, blend);
            leftFieldOfView = view.fieldOfView;
            if (zoomOnly) return;
            if (moveCamera) MoveCamera(blend);
            else MoveArms(blend, deltaTime, wants);
        }

        void MoveCamera(float blend)
        {
            Transform eye = view.transform, sight = shown.aimedView.transform;
            // Your look script turns the camera: then only its place goes to the sight.
            turnedByOthers |= cameraHome.Return();
            eye.position = Vector3.Lerp(eye.position, sight.position, blend);
            if (!turnedByOthers) eye.rotation = Quaternion.Slerp(eye.rotation, sight.rotation, blend);
            cameraHome.Leave();
        }

        void MoveArms(float blend, float deltaTime, bool wants)
        {
            Transform moved = Moved, eye = view.transform;
            bool cameraOnArms = eye.IsChildOf(moved);
            movedHome.Return();
            if (cameraOnArms) cameraHome.Return();
            Vector3 eyePosition = eye.position;
            Quaternion eyeRotation = eye.rotation;
            FollowSight(deltaTime, wants);
            // The sight goes from its place at the hip to the camera, and what holds it follows.
            Vector3 position = Vector3.Lerp(moved.TransformPoint(sightPosition), eyePosition, blend);
            Quaternion rotation = Quaternion.Slerp(moved.rotation * sightRotation, eyeRotation, blend);
            moved.rotation = rotation * Quaternion.Inverse(sightRotation);
            moved.position += position - moved.TransformPoint(sightPosition);
            movedHome.Leave();
            if (cameraOnArms)   // it went along: it stays where it was
            {
                eye.SetPositionAndRotation(eyePosition, eyeRotation);
                cameraHome.Leave();
            }
        }

        void ReadSight(out Vector3 position, out Quaternion rotation)
        {
            Transform moved = Moved, sight = shown.aimedView.transform;
            position = moved.InverseTransformPoint(sight.position);
            rotation = Quaternion.Inverse(moved.rotation) * sight.rotation;
        }

        /// <summary>The arms breathe and sway with their animation: the sight stays in the middle all the same. Fast moves
        /// (a shot's kick) still show, and so do big ones (a reload). Where the sight then stays for a second is its place:
        /// aiming that began in the middle of a reload ends in the middle of the screen too.</summary>
        void FollowSight(float deltaTime, bool wants)
        {
            ReadSight(out Vector3 position, out Quaternion rotation);
            if (wants && AimAmount < 1f)
            {
                sightHomePosition = position;
                sightHomeRotation = rotation;
            }
            if (Nearby(position, rotation, restPosition, restRotation)) restTime += Mathf.Min(deltaTime, 0.1f);
            else
            {
                restPosition = position;
                restRotation = rotation;
                restTime = 0f;
            }
            if (restTime >= RestSeconds)
            {
                sightHomePosition = restPosition;
                sightHomeRotation = restRotation;
            }
            bool nearby = Nearby(position, rotation, sightHomePosition, sightHomeRotation);
            float follow = sightFollow <= 0f ? 1f : Mathf.Clamp01(deltaTime * sightFollow);
            sightPosition = Vector3.Lerp(sightPosition, nearby ? position : sightHomePosition, follow);
            sightRotation = Quaternion.Slerp(sightRotation, nearby ? rotation : sightHomeRotation, follow);
        }

        bool Nearby(Vector3 position, Quaternion rotation, Vector3 otherPosition, Quaternion otherRotation) =>
            Vector3.Scale(position - otherPosition, Moved.lossyScale).magnitude < NearbyMetres && Quaternion.Angle(rotation, otherRotation) < NearbyDegrees;

        /// <summary>Where an object is without aiming. When a script or an animation put it elsewhere since the last frame
        /// (sway, a look script), that is its place now.</summary>
        struct Home
        {
            readonly Transform what;
            Vector3 position, leftPosition;
            Quaternion rotation, leftRotation;

            public Home(Transform what)
            {
                this.what = what;
                position = leftPosition = what.localPosition;
                rotation = leftRotation = what.localRotation;
            }

            /// <summary>Back to its place. True when something else turned it.</summary>
            public bool Return()
            {
                bool turned = !what.localRotation.Equals(leftRotation);
                if (!what.localPosition.Equals(leftPosition)) position = what.localPosition;
                if (turned) rotation = what.localRotation;
                what.localPosition = position;
                what.localRotation = rotation;
                return turned;
            }

            public void Leave()
            {
                leftPosition = what.localPosition;
                leftRotation = what.localRotation;
            }
        }

        // ------------------------------------------------------------------------------------------------------------
        // The aim key, with the Input Manager or the Input System, whichever the project uses
        // ------------------------------------------------------------------------------------------------------------
#if ENABLE_LEGACY_INPUT_MANAGER
        static bool IsDown(KeyCode key) => key != KeyCode.None && Input.GetKey(key);
#elif TRIAXIS_ARMORY_INPUT_SYSTEM && ENABLE_INPUT_SYSTEM
#if UNITY_6000_5_OR_NEWER
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
        static KeyCode mappedFrom = KeyCode.None;
#if UNITY_6000_5_OR_NEWER
        [Unity.Scripting.LifecycleManagement.NoAutoStaticsCleanup]
#endif
        static Key mapped = Key.None;

        static bool IsDown(KeyCode key)
        {
            var mouse = Mouse.current;
            switch (key)
            {
                case KeyCode.None: return false;
                case KeyCode.Mouse0: return mouse != null && mouse.leftButton.isPressed;
                case KeyCode.Mouse1: return mouse != null && mouse.rightButton.isPressed;
                case KeyCode.Mouse2: return mouse != null && mouse.middleButton.isPressed;
                case KeyCode.Mouse3: return mouse != null && mouse.backButton.isPressed;
                case KeyCode.Mouse4: return mouse != null && mouse.forwardButton.isPressed;
            }
            if (Keyboard.current == null) return false;
            if (key != mappedFrom)
            {
                mappedFrom = key;
                mapped = KeyOf(key);
            }
            return mapped != Key.None && Keyboard.current[mapped].isPressed;
        }

        internal static Key KeyOf(KeyCode key)
        {
            string name = key.ToString();
            if (name.StartsWith("Alpha", StringComparison.Ordinal)) name = "Digit" + name.Substring(5);
            else if (name.StartsWith("Keypad", StringComparison.Ordinal)) name = "Numpad" + name.Substring(6);
            else if (name == "LeftControl") name = "LeftCtrl";
            else if (name == "RightControl") name = "RightCtrl";
            else if (name == "Return") name = "Enter";
            return Enum.TryParse(name, true, out Key found) ? found : Key.None;
        }
#else
        static bool IsDown(KeyCode key) => false;
#endif
    }
}
