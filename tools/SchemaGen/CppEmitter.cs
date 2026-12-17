using System.Text;

namespace Vitro.SchemaGen;

// native/core/settings_fields.g.{h,cpp}: the generated keys' fields, JSON reading and writing, and clamping.
internal static class CppEmitter
{
    public const string HeaderPath = "native/core/settings_fields.g.h";
    public const string SourcePath = "native/core/settings_fields.g.cpp";

    public static string Header(IReadOnlyList<SettingKey> keys)
    {
        var b = new StringBuilder();
        b.Append(Banner.Cpp);
        b.Append("""
            #pragma once

            #include "pinned_app.h"
            #include "settings_tables.g.h"

            #include <cstdint>
            #include <iterator>
            #include <optional>
            #include <string>
            #include <vector>

            // NOLINTNEXTLINE(readability-identifier-naming): C++/WinRT's own namespace, declared ahead
            namespace winrt::Windows::Data::Json {
            struct JsonObject;
            } // namespace winrt::Windows::Data::Json

            namespace vitro {

            // The settings the schema describes in full; Settings (settings.h) adds the hand-written ones.
            struct SettingsFields {

            """);
        foreach (var k in keys.Where(k => !k.Custom))
            b.Append(Banner.Commented("    ", Field(k), k.Comment));
        b.Append("""
            };

            namespace settings_gen {
            // Reads the keys present with their JSON type; the others keep their values.
            void ReadJson(const winrt::Windows::Data::Json::JsonObject& o, SettingsFields& s);
            // Writes every key, in schema order (an empty enum marked omitWhenEmpty is left out).
            void WriteJson(const winrt::Windows::Data::Json::JsonObject& o, const SettingsFields& s);
            // Numbers into their range (NaN: the default), unknown enum values to their fallback.
            void Clamp(SettingsFields& s);
            } // namespace settings_gen

            } // namespace vitro

            """);
        return b.ToString();
    }

    public static string Source(IReadOnlyList<SettingKey> keys)
    {
        var gen = keys.Where(k => !k.Custom).ToList();
        var b = new StringBuilder();
        b.Append(Banner.Cpp);
        b.Append(Helpers).Append('\n');
        b.Append("void ReadJson(const json::JsonObject& o, SettingsFields& s)\n{\n");
        foreach (var k in gen)
            b.Append("    ").Append(Read(k)).Append('\n');
        b.Append("}\n\nvoid WriteJson(const json::JsonObject& o, const SettingsFields& s)\n{\n");
        foreach (var k in gen)
            Write(b, k);
        b.Append("}\n\nvoid Clamp(SettingsFields& s)\n{\n    const SettingsFields d;\n");
        foreach (var k in gen)
            Clamp(b, k);
        b.Append("}\n\n} // namespace vitro::settings_gen\n");
        return b.ToString();
    }

    private static string Field(SettingKey k) => k.Type switch
    {
        "bool" => $"bool {k.Name} = {(k.DefaultBool ? "true" : "false")};",
        "number" when k.Integer => $"int {k.Name} = {k.DefaultNumber};",
        "number" => $"double {k.Name} = {k.DefaultNumber};",
        "stringArray" when k.DefaultTable is { } t => $"std::vector<std::wstring> {k.Name}{{std::begin({t.Cpp}), std::end({t.Cpp})}};",
        "stringArray" when k.DefaultList.Count == 0 => $"std::vector<std::wstring> {k.Name};",
        "stringArray" => $"std::vector<std::wstring> {k.Name}{{{string.Join(", ", k.DefaultList.Select(Wide))}}};",
        "pins" when k.Optional => $"std::optional<std::vector<PinnedApp>> {k.Name};",
        "pins" => $"std::vector<PinnedApp> {k.Name};",
        "tint" => $"uint32_t {k.Name} = 0x{k.DefaultTint:X6};",
        _ => k.DefaultText.Length == 0 ? $"std::wstring {k.Name};" : $"std::wstring {k.Name} = {Wide(k.DefaultText)};",
    };

    private static string Read(SettingKey k) => k.Type switch
    {
        "bool" => $"ReadFlag(o, L\"{k.Name}\", s.{k.Name});",
        "number" when k.Integer => $"ReadInteger(o, L\"{k.Name}\", s.{k.Name}, {k.MinText}, {k.MaxText});",
        "number" => $"ReadNumber(o, L\"{k.Name}\", s.{k.Name});",
        "stringArray" => $"ReadStringListJson(o, L\"{k.Name}\", s.{k.Name});",
        "pins" when k.Optional => $"if (std::vector<PinnedApp> v; ReadPinsJson(o, L\"{k.Name}\", v))\n        s.{k.Name} = std::move(v);",
        "pins" => $"ReadPinsJson(o, L\"{k.Name}\", s.{k.Name});",
        "tint" => $"ReadTintJson(o, L\"{k.Name}\", s.{k.Name});",
        _ => $"ReadText(o, L\"{k.Name}\", s.{k.Name});",
    };

    private static void Write(StringBuilder b, SettingKey k)
    {
        string call = k.Type switch
        {
            "bool" => $"WriteFlag(o, L\"{k.Name}\", s.{k.Name});",
            "number" => $"WriteNumber(o, L\"{k.Name}\", s.{k.Name});",
            "stringArray" => $"WriteStringListJson(o, L\"{k.Name}\", s.{k.Name});",
            "pins" when k.Optional => $"WritePinsJson(o, L\"{k.Name}\", *s.{k.Name});",
            "pins" => $"WritePinsJson(o, L\"{k.Name}\", s.{k.Name});",
            "tint" => $"WriteText(o, L\"{k.Name}\", TintText(s.{k.Name}));",
            _ => $"WriteText(o, L\"{k.Name}\", s.{k.Name});",
        };
        if (k.OmitWhenEmpty)
            b.Append($"    if (!s.{k.Name}.empty())\n        {call}\n");
        else if (k.IsPins && k.Optional)
            b.Append($"    if (s.{k.Name})\n        {call}\n");
        else
            b.Append("    ").Append(call).Append('\n');
    }

    private static void Clamp(StringBuilder b, SettingKey k)
    {
        if (k.IsList)
        {
            b.Append($"    Normalize{k.Normalize}(s.{k.Name}{(k.MaxCount != null ? ", " + k.CppMaxName : "")});\n");
        }
        else if (k.IsPins && k.Optional)
        {
            b.Append($"    if (s.{k.Name} && s.{k.Name}->size() > {k.CppMaxName})\n        s.{k.Name}->resize({k.CppMaxName});\n");
        }
        else if (k.IsPins)
        {
            b.Append($"    if (s.{k.Name}.size() > {k.CppMaxName})\n        s.{k.Name}.resize({k.CppMaxName});\n");
        }
        else if (k.IsTint)
        {
            b.Append($"    s.{k.Name} &= 0xFFFFFF;\n");
        }
        else if (k.IsLanguage)
        {
            b.Append($"    NormalizeLanguage(s.{k.Name});\n");
        }
        else if (k.IsNumber && k.Integer)
        {
            b.Append($"    s.{k.Name} = std::clamp(s.{k.Name}, {k.MinText}, {k.MaxText});\n");
        }
        else if (k.IsNumber)
        {
            string clamped = $"Clamped(s.{k.Name}, {k.MinText}, {k.MaxText}, d.{k.Name})";
            b.Append($"    s.{k.Name} = {(k.Round ? $"std::round({clamped})" : clamped)};\n");
        }
        else if (k.IsEnum)
        {
            string values = string.Join(", ", k.Values.Select(Wide));
            string fix = k.Fallback!.Length == 0 ? $"s.{k.Name}.clear();" : $"s.{k.Name} = {Wide(k.Fallback)};";
            b.Append($"    if (!OneOf(s.{k.Name}, {{{values}}}))\n        {fix}\n");
        }
    }

    private static string Wide(string text) => "L\"" + text.Replace("\\", "\\\\").Replace("\"", "\\\"") + "\"";

    private const string Helpers = """
        #include "settings_fields.g.h"
        #include "settings_values.h"

        #include <winrt/Windows.Foundation.Collections.h>
        #include <winrt/Windows.Data.Json.h>
        #include <winrt/Windows.Foundation.h>

        #include <algorithm>
        #include <cmath>
        #include <initializer_list>
        #include <utility>

        namespace json = winrt::Windows::Data::Json;

        namespace vitro::settings_gen {

        namespace {

        void ReadFlag(const json::JsonObject& o, const wchar_t* key, bool& value)
        {
            if (o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::Boolean)
                value = o.GetNamedBoolean(key);
        }

        void ReadNumber(const json::JsonObject& o, const wchar_t* key, double& value)
        {
            if (o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::Number)
                value = o.GetNamedNumber(key);
        }

        // An integer: a number, clamped and rounded as it is read.
        void ReadInteger(const json::JsonObject& o, const wchar_t* key, int& value, double lo, double hi)
        {
            if (!o.HasKey(key) || o.GetNamedValue(key).ValueType() != json::JsonValueType::Number)
                return;
            const double raw = o.GetNamedNumber(key);
            if (raw == raw)
                value = static_cast<int>(std::lround(std::clamp(raw, lo, hi)));
        }

        void ReadText(const json::JsonObject& o, const wchar_t* key, std::wstring& value)
        {
            if (o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::String)
                value = std::wstring(o.GetNamedString(key));
        }

        void WriteFlag(const json::JsonObject& o, const wchar_t* key, bool value) { o.SetNamedValue(key, json::JsonValue::CreateBooleanValue(value)); }

        void WriteNumber(const json::JsonObject& o, const wchar_t* key, double value) { o.SetNamedValue(key, json::JsonValue::CreateNumberValue(value)); }

        void WriteText(const json::JsonObject& o, const wchar_t* key, const std::wstring& v) { o.SetNamedValue(key, json::JsonValue::CreateStringValue(v)); }

        // NaN takes the default.
        double Clamped(double value, double lo, double hi, double fallback) { return value != value ? fallback : std::clamp(value, lo, hi); }

        bool OneOf(const std::wstring& value, std::initializer_list<const wchar_t*> values)
        {
            return std::ranges::any_of(values, [&](const wchar_t* v) { return value == v; });
        }

        } // namespace

        """;
}
