using System.Text.Json.Nodes;

namespace Vitro.Settings;

// What the app gives the core for a widget preview that the core has not got (widget-face's "example",
// docs/SETTINGS-PROTOCOL.md): a digital clock's cities, and example readings of the kinds the core
// reads only for a widget on the desktop. Data only: the core draws the face.
internal static class WidgetExamples
{
    private const long Gb = 1L << 30, Mb = 1L << 20;

    // Null when the core's own data does for `kind`.
    public static JsonObject? For(string kind, IReadOnlyList<string>? cities = null)
    {
        var o = new JsonObject();
        switch (kind)
        {
            case "bluetooth":
                o["bluetooth"] = new JsonArray(
                    Device(Loc.T("Headphones"), "headset", 82), Device(Loc.T("Keyboard"), "keyboard", 64),
                    Device(Loc.T("Mouse"), "mouse", 18), Device(Loc.T("Gamepad"), "gamepad", 45));
                break;
            case "disks":
                o["drives"] = new JsonArray(
                    Drive("C", "Windows", 479 * Gb, 182 * Gb, system: true), Drive("D", "Data", 929 * Gb, 604 * Gb),
                    Drive("E", "Kingston", 64 * Gb, 51 * Gb, removable: true));
                break;
            case "recyclebin":
                o["bin"] = new JsonObject { ["items"] = 12, ["bytes"] = 340 * Mb };
                break;
        }
        if (cities is { Count: > 0 } && kind == "digital")
            o["cities"] = new JsonArray(cities.Select(c => (JsonNode)c).ToArray());
        return o.Count > 0 ? o : null;
    }

    private static JsonObject Device(string name, string kind, int percent) =>
        new() { ["name"] = name, ["kind"] = kind, ["percent"] = percent };

    private static JsonObject Drive(string letter, string label, long total, long free, bool system = false, bool removable = false) =>
        new() { ["letter"] = letter, ["label"] = label, ["total"] = total, ["free"] = free, ["system"] = system, ["removable"] = removable };
}
