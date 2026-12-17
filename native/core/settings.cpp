#include "settings.h"

#include "settings_values.h"

#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.h>

#include <algorithm>
#include <string_view>
#include <vector>

namespace json = winrt::Windows::Data::Json;

namespace vitro {

namespace {

// A surface's own material (materialTaskbar, ...): an object, its missing values the
// global material's; null: none, the global one; anything else keeps what there was.
void ReadMaterialsJson(const json::JsonObject& o, Settings& s)
{
    for (size_t i = 1; i < kMaterialSurfaces; ++i) {
        const wchar_t* key = kMaterialKeys[i];
        if (!o.HasKey(key))
            continue;
        const auto type = o.GetNamedValue(key).ValueType();
        if (type == json::JsonValueType::Null) {
            s.materials[i].reset();
            continue;
        }
        if (type != json::JsonValueType::Object)
            continue;
        const json::JsonObject m = o.GetNamedObject(key);
        Material out = s.MaterialFor(MaterialSurface::Global);
        auto num = [&](const wchar_t* k, double& v) {
            if (m.HasKey(k) && m.GetNamedValue(k).ValueType() == json::JsonValueType::Number)
                v = m.GetNamedNumber(k);
        };
        if (m.HasKey(L"preset") && m.GetNamedValue(L"preset").ValueType() == json::JsonValueType::String)
            out.preset = std::wstring(m.GetNamedString(L"preset"));
        num(L"transparency", out.transparency);
        num(L"blur", out.blur);
        num(L"refraction", out.refraction);
        num(L"edge", out.edge);
        num(L"dispersion", out.dispersion);
        num(L"highlight", out.highlight);
        num(L"shadow", out.shadow);
        ReadTintJson(m, L"tint", out.tint);
        s.materials[i] = std::move(out);
    }
}

void WriteMaterialsJson(const json::JsonObject& o, const Settings& s)
{
    for (size_t i = 1; i < kMaterialSurfaces; ++i) {
        if (!s.materials[i]) {
            o.SetNamedValue(kMaterialKeys[i], json::JsonValue::CreateNullValue());
            continue;
        }
        const Material& m = *s.materials[i];
        json::JsonObject e;
        auto num = [&](const wchar_t* k, double v) { e.SetNamedValue(k, json::JsonValue::CreateNumberValue(v)); };
        e.SetNamedValue(L"preset", json::JsonValue::CreateStringValue(m.preset));
        num(L"transparency", m.transparency);
        num(L"blur", m.blur);
        num(L"refraction", m.refraction);
        num(L"edge", m.edge);
        num(L"dispersion", m.dispersion);
        num(L"highlight", m.highlight);
        num(L"shadow", m.shadow);
        e.SetNamedValue(L"tint", json::JsonValue::CreateStringValue(TintText(m.tint)));
        o.SetNamedValue(kMaterialKeys[i], e);
    }
}

// The ranges of the material's values (the global one's and each surface's).
void ClampMaterial(Material& m)
{
    auto c = [](double& v, double lo, double hi, double fallback) {
        v = v != v ? fallback : std::clamp(v, lo, hi); // NaN -> fallback
    };
    const Material d;
    c(m.transparency, 0, 1, d.transparency);
    c(m.blur, 0, 1, d.blur);
    c(m.refraction, 0, 60, d.refraction);
    c(m.edge, 1, 80, d.edge);
    c(m.dispersion, 0, 0.5, d.dispersion);
    c(m.highlight, 0, 1, d.highlight);
    c(m.shadow, 0, 1, d.shadow);
    m.tint &= 0xFFFFFF;
    if (m.preset != L"liquid" && m.preset != L"frosted")
        m.preset = L"custom";
}

// Global's is always none: the global material is Settings' own fields.
void ClampMaterials(std::array<std::optional<Material>, kMaterialSurfaces>& materials)
{
    materials[size_t(MaterialSurface::Global)].reset();
    for (auto& m : materials)
        if (m)
            ClampMaterial(*m);
}

// The hand-written keys (schema/settings.schema.json marks them "codegen": "custom"), read
// after the generated ones: the surfaces' materials start from the global material.
void ReadCustomJson(const json::JsonObject& o, Settings& s)
{
    auto flag = [&](const wchar_t* k, bool& v) {
        if (o.HasKey(k) && o.GetNamedValue(k).ValueType() == json::JsonValueType::Boolean)
            v = o.GetNamedBoolean(k);
    };
    ReadMaterialsJson(o, s);
    // Version 1 saved the old default (off) along with everything else; from
    // version 2 the notifications are on unless turned off since.
    bool v1 = o.HasKey(L"version") && o.GetNamedValue(L"version").ValueType() == json::JsonValueType::Number && o.GetNamedNumber(L"version") < 2;
    if (!v1)
        flag(L"notifyListener", s.notifyListener);
    flag(L"barDodge", s.barDodge);
    // Before barDodge, autoHide "dodge" said the same.
    if (o.HasKey(L"autoHide") && o.GetNamedValue(L"autoHide").ValueType() == json::JsonValueType::String && o.GetNamedString(L"autoHide") == L"dodge" &&
        !o.HasKey(L"barDodge"))
        s.barDodge = true;
    ReadStringListJson(o, L"menuBarItems", s.menuBarItems);
    for (auto& item : s.menuBarItems)
        if (item == L"atrium")
            item = L"vitro";
    // The rows; before them, a list of modules two to a row (controlModules), read into rows.
    if (o.HasKey(L"controlRows")) {
        ReadStringListJson(o, L"controlRows", s.controlRows);
    } else if (o.HasKey(L"controlModules")) {
        std::vector<std::wstring> modules{L"stage"}; // not a list: as it was by default
        ReadStringListJson(o, L"controlModules", modules);
        s.controlRows = ControlRowsFromModules(std::move(modules));
    }
}

// The menu bar's known entries only (and those always on it), each once, in its own order.
void NormalizeMenuBar(std::vector<std::wstring>& list)
{
    std::vector<std::wstring> kept;
    auto fixed = [](const wchar_t* id) { return std::ranges::any_of(kMenuBarFixedItems, [&](const wchar_t* f) { return std::wstring_view(f) == id; }); };
    for (const wchar_t* id : kMenuBarItems)
        if (fixed(id) || std::ranges::find(list, id) != list.end())
            kept.emplace_back(id);
    list = std::move(kept);
}

void WriteCustomJson(const json::JsonObject& o, const Settings& s)
{
    auto flag = [&](const wchar_t* k, bool v) { o.SetNamedValue(k, json::JsonValue::CreateBooleanValue(v)); };
    WriteMaterialsJson(o, s);
    flag(L"notifyListener", s.notifyListener);
    flag(L"barDodge", s.barDodge);
    WriteStringListJson(o, L"menuBarItems", s.menuBarItems);
    WriteStringListJson(o, L"controlRows", s.controlRows);
}

} // namespace

Material Settings::MaterialFor(MaterialSurface surface) const
{
    if (const auto& own = materials[size_t(surface)])
        return *own;
    return Material{preset, transparency, blur, refraction, edge, dispersion, highlight, shadow, tint};
}

void Settings::Clamp()
{
    settings_gen::Clamp(*this);
    NormalizeControlRows(controlRows);
    NormalizeMenuBar(menuBarItems);
    ClampMaterials(materials);
}

std::wstring Settings::ToJson() const
{
    json::JsonObject o;
    o.SetNamedValue(L"version", json::JsonValue::CreateNumberValue(Settings::kVersion));
    settings_gen::WriteJson(o, *this);
    WriteCustomJson(o, *this);
    return std::wstring(o.Stringify());
}

bool Settings::FromJson(const std::wstring& text, const Settings& base, Settings& out)
{
    json::JsonObject o{nullptr};
    if (!json::JsonObject::TryParse(text, o))
        return false;
    Settings s = base;
    settings_gen::ReadJson(o, s);
    ReadCustomJson(o, s);
    s.Clamp();
    out = s;
    return true;
}

} // namespace vitro
