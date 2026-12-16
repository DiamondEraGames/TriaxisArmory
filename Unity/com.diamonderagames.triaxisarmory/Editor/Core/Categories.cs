// TriaxisArmory for Unity - Diamond Era Games
// What an export is: weapons, or one kind of attachment. The ids are the ones the Blender add-on sorts by.

namespace DiamondEraGames.TriaxisArmory.Core
{
    public enum Category
    {
        Weapons,
        Scopes,
        LasersLights,
        Underbarrels,
        Stocks,
        Grips,
        Muzzles,
        Other,
    }

    public static class Categories
    {
        public static readonly Category[] All =
        {
            Category.Weapons, Category.Scopes, Category.LasersLights, Category.Underbarrels,
            Category.Stocks, Category.Grips, Category.Muzzles, Category.Other,
        };

        public static string Id(Category c)
        {
            switch (c)
            {
                case Category.Weapons: return "weapons";
                case Category.Scopes: return "scopes";
                case Category.LasersLights: return "lasers_lights";
                case Category.Underbarrels: return "underbarrels";
                case Category.Stocks: return "stocks";
                case Category.Grips: return "grips";
                case Category.Muzzles: return "muzzles";
                default: return "other";
            }
        }

        /// <summary>The menu entry, as in Unreal: "Export Weapons to Blender", ...</summary>
        public static string MenuLabel(Category c)
        {
            switch (c)
            {
                case Category.Weapons: return "Export Weapons to Blender";
                case Category.Scopes: return "Export Scopes to Blender";
                // U+2215 (division slash): a plain "/" would open a submenu in Unity's menus
                case Category.LasersLights: return "Export Lasers∕Lights to Blender";
                case Category.Underbarrels: return "Export Underbarrels to Blender";
                case Category.Stocks: return "Export Stocks to Blender";
                case Category.Grips: return "Export Grips to Blender";
                case Category.Muzzles: return "Export Muzzles to Blender";
                default: return "Export Other to Blender";
            }
        }

        public static string Plural(Category c)
        {
            switch (c)
            {
                case Category.Weapons: return "weapons";
                case Category.Scopes: return "scopes";
                case Category.LasersLights: return "lasers/lights";
                case Category.Underbarrels: return "underbarrels";
                case Category.Stocks: return "stocks";
                case Category.Grips: return "grips";
                case Category.Muzzles: return "muzzles";
                default: return "other attachments";
            }
        }

        /// <summary>What the command does, in plain words (the Help window and the menu's status line).</summary>
        public static string Description(Category c)
        {
            switch (c)
            {
                case Category.Weapons:
                    return "Sends the selected models to a Blender file as weapons. Each weapon is placed at the origin and gets " +
                           "its own action in Blender's Action Editor (no keyframes are added). Pick an action to show its weapon.";
                case Category.Scopes:
                    return "Sends the selected models as scopes and sights. Every weapon in the Blender file gets a copy, " +
                           "placed above it.";
                case Category.LasersLights:
                    return "Sends the selected models as lasers and lights. Every weapon gets a copy, placed to its right.";
                case Category.Underbarrels:
                    return "Sends the selected models as underbarrel attachments (grenade launchers, shotguns, bipods). " +
                           "Every weapon gets a copy, placed under the front of the gun.";
                case Category.Stocks:
                    return "Sends the selected models as stocks. Every weapon gets a copy, placed behind it.";
                case Category.Grips:
                    return "Sends the selected models as grips. Every weapon gets a copy, placed under the back of the gun.";
                case Category.Muzzles:
                    return "Sends the selected models as muzzle devices (suppressors, brakes, flash hiders). Every weapon " +
                           "gets a copy, placed in front of the barrel.";
                default:
                    return "Sends the selected models as other attachments (magazines, charms, anything else). Every weapon " +
                           "gets a copy, placed to its left.";
            }
        }

        public static bool IsAttachment(Category c) => c != Category.Weapons;
    }
}
