// TriaxisArmory for Unity - Diamond Era Games
// The prefab from Blender in a running game: its Animator plays, Weapon Aim aims while the arms move, and weapons switch.

using System.Collections;
using System.Linq;
using NUnit.Framework;
using UnityEditor;
using UnityEditor.SceneManagement;
using UnityEngine;
using UnityEngine.SceneManagement;
using UnityEngine.TestTools;

namespace DiamondEraGames.TriaxisArmory.Tests
{
    public partial class TriaxisArmoryUnityTests
    {
        static WeaponAim InGame() => SceneManager.GetActiveScene().GetRootGameObjects().Select(o => o.GetComponent<WeaponAim>()).First(a => a != null);

        static float SightOff(WeaponAim aim) => (aim.Current.aimedView.transform.position - aim.view.transform.position).magnitude;

        static bool Playing(Animator animator, string state) => animator.GetCurrentAnimatorStateInfo(0).IsName(state);

        [UnityTest, Order(13)]
        public IEnumerator Play_AimsWhileTheAnimationRuns()
        {
            Build("arms");
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
            InScene(Prefab("arms"));
            bool options = EditorSettings.enterPlayModeOptionsEnabled;
            var which = EditorSettings.enterPlayModeOptions;
            EditorSettings.enterPlayModeOptionsEnabled = true;
            EditorSettings.enterPlayModeOptions = EnterPlayModeOptions.DisableDomainReload;
            yield return new EnterPlayMode();
            Application.runInBackground = true;
            var aim = InGame();
            var arms = aim.arms;
            var animator = aim.armsAnimator;
            float fov = aim.view.fieldOfView;
            for (int i = 0; i < 3; i++) yield return null;

            string idle = aim.Current.animation;
            Assert.IsTrue(Playing(animator, idle), "the shown weapon's animation plays by itself: " + idle);
            float before = animator.GetCurrentAnimatorStateInfo(0).normalizedTime, end = Time.time + 0.3f;
            while (Time.time < end) yield return null;
            Assert.Greater(animator.GetCurrentAnimatorStateInfo(0).normalizedTime, before, "and it runs");

            aim.AimIn();
            end = Time.time + 3f;
            while (aim.AimAmount < 1f && Time.time < end) yield return null;
            Assert.AreEqual(1f, aim.AimAmount, "aimed in");
            Assert.AreEqual(aim.Current.aimedView.fieldOfView, aim.view.fieldOfView, 0.01f, "with the aimed field of view");
            animator.speed = 0f;   // the arms hold still: the sight settles in the middle
            end = Time.time + 2.2f;   // a second at rest, then it settles
            while (Time.time < end) yield return null;
            Assert.Less(SightOff(aim), Exact * 2f, "the sight is at the camera");
            Assert.Less(Quaternion.Angle(aim.Current.aimedView.transform.rotation, aim.view.transform.rotation), 0.1f, "and straight");
            animator.speed = 1f;

            // Another animation, while aimed in.
            string other = animator.runtimeAnimatorController.animationClips.Select(c => c.name).First(n => n != idle);
            aim.Play(other);
            yield return null;
            yield return null;
            Assert.IsTrue(Playing(animator, other), "Play(\"" + other + "\")");
            Assert.AreEqual(1f, aim.AimAmount, "still aimed in");

            aim.AimOut();
            end = Time.time + 3f;
            while (aim.AimAmount > 0f && Time.time < end) yield return null;
            yield return null;
            Assert.AreEqual(0f, aim.AimAmount, "back out");
            Assert.AreEqual(fov, aim.view.fieldOfView, 0.01f, "with the field of view from before");
            Assert.Greater(SightOff(aim), 0.02f, "the arms are back at the hip");

            aim.ShowWeapon("Pistol_Test");
            yield return null;
            yield return null;
            Assert.AreEqual("Pistol_Test", aim.Current.weapon.name);
            Assert.IsTrue(Playing(animator, aim.Current.animation), "the other weapon brings its own animation: " + aim.Current.animation);
            Assert.IsTrue(arms != null && arms.gameObject.activeInHierarchy);

            yield return new ExitPlayMode();
            EditorSettings.enterPlayModeOptions = which;
            EditorSettings.enterPlayModeOptionsEnabled = options;
            EditorSceneManager.NewScene(NewSceneSetup.EmptyScene, NewSceneMode.Single);
        }
    }
}
