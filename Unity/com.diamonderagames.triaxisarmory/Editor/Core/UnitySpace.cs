// TriaxisArmory for Unity - Diamond Era Games
// From Blender's space back to Unity's: the exact inverse of BlenderSpace (Geometry.cs). All matrices are row-major 4x4.
//
// C turns a Unity point into a Blender point, (x, y, z) -> (-x, -z, y); M = diag(-1, 1, 1).
//   a point                        C^-1 p
//   an object's place (a weapon)   C^-1 W C      its mesh went through C itself, so its own axes turn too
//   a bone                         C^-1 B M      as BlenderSpace.Frame wrote it
//   a view (X ahead, Y left, Z up) its axes and point turned, as a Unity camera (Z ahead, Y up)

using System;

namespace DiamondEraGames.TriaxisArmory.Core
{
    public static class UnitySpace
    {
        public static void Point(double x, double y, double z, out double ux, out double uy, out double uz)
        {
            ux = -x;
            uy = z;
            uz = -y;
        }

        /// <summary>C^-1 applied to every column of a Blender matrix.</summary>
        static double[] Turned(double[] m)
        {
            var r = new double[16];
            for (int c = 0; c < 4; c++)
            {
                r[c] = -m[c];
                r[4 + c] = m[8 + c];
                r[8 + c] = -m[4 + c];
            }
            r[15] = 1.0;
            r[12] = r[13] = r[14] = 0.0;
            return r;
        }

        /// <summary>An object's place, with its scale if it has one.</summary>
        public static double[] Place(double[] blender)
        {
            var t = Turned(blender);
            // times C: the columns are -x, z, -y of the turned matrix's columns
            for (int r = 0; r < 3; r++)
            {
                double x = t[r * 4], y = t[r * 4 + 1], z = t[r * 4 + 2];
                t[r * 4] = -x;
                t[r * 4 + 1] = z;
                t[r * 4 + 2] = -y;
            }
            return t;
        }

        /// <summary>A bone.</summary>
        public static double[] Bone(double[] blender)
        {
            var t = Turned(blender);
            for (int r = 0; r < 3; r++) t[r * 4] = -t[r * 4];
            return t;
        }

        /// <summary>A camera's view, as the place of a Unity camera.</summary>
        public static double[] View(double[] blender)
        {
            var t = Turned(blender);
            // Unity's camera looks along its Z with Y up, and its X points right (left-handed): X = -left, Y = up, Z = ahead
            for (int r = 0; r < 3; r++)
            {
                double ahead = t[r * 4], left = t[r * 4 + 1], up = t[r * 4 + 2];
                t[r * 4] = -left;
                t[r * 4 + 1] = up;
                t[r * 4 + 2] = ahead;
            }
            return t;
        }

        /// <summary>A direction in a weapon's or attachment's own space.</summary>
        public static double[] Direction(double[] blender)
        {
            Point(blender[0], blender[1], blender[2], out double x, out double y, out double z);
            return new[] { x, y, z };
        }

        public static double LinearToGamma(double c)
        {
            if (c <= 0.0031308) return Math.Max(0.0, c) * 12.92;
            return 1.055 * Math.Pow(c, 1.0 / 2.4) - 0.055;
        }

        /// <summary>The vertical field of view (Unity's) of a picture this wide with this horizontal one (Blender's panel).</summary>
        public static double VerticalFieldOfView(double horizontalDegrees, double aspect)
        {
            double half = Math.Tan(Math.Min(170.0, Math.Max(1.0, horizontalDegrees)) * Math.PI / 360.0);
            return Math.Atan(half / Math.Max(1e-3, aspect)) * 360.0 / Math.PI;
        }
    }
}
