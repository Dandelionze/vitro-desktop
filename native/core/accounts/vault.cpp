#include "accounts/vault.h"

#include "accounts/totp.h"

#include <bcrypt.h>
#include <objbase.h>

#include <algorithm>

namespace vitro::accounts {
namespace json = winrt::Windows::Data::Json;

namespace {
JsonArray Strings(const std::vector<std::wstring>& list)
{
    JsonArray a;
    for (const auto& s : list)
        a.Append(JsonValue::CreateStringValue(s));
    return a;
}

std::vector<std::wstring> StringsOf(const JsonObject& o, const wchar_t* key)
{
    std::vector<std::wstring> out;
    if (!o)
        return out;
    const auto v = o.TryLookup(key);
    if (!v || v.ValueType() != json::JsonValueType::Array)
        return out;
    for (const auto& s : v.GetArray())
        if (s.ValueType() == json::JsonValueType::String && !s.GetString().empty())
            out.emplace_back(s.GetString());
    return out;
}

std::wstring Lower(std::wstring s)
{
    for (auto& c : s)
        c = wchar_t(towlower(c));
    return s;
}

uint32_t Random(uint32_t bound)
{
    // Rejection sampling: no modulo bias.
    const uint32_t limit = UINT32_MAX - UINT32_MAX % bound;
    for (;;) {
        uint32_t v = 0;
        BCryptGenRandom(nullptr, reinterpret_cast<PUCHAR>(&v), sizeof(v), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
        if (v < limit)
            return v % bound;
    }
}
} // namespace

void WriteVaultLinks(JsonObject& o, const VaultLinks& links)
{
    JsonArray list;
    for (const auto& link : links) {
        JsonObject entry;
        SetStr(entry, L"service", link.service);
        SetStr(entry, L"id", link.id);
        list.Append(entry);
    }
    o.SetNamedValue(L"links", list);
    // Older readers understand only the first link.
    SetStr(o, L"linkService", links.empty() ? L"" : links.begin()->service);
    SetStr(o, L"linkId", links.empty() ? L"" : links.begin()->id);
}

JsonObject VaultEntryJson(const VaultEntry& e)
{
    JsonObject o;
    SetStr(o, L"id", e.id);
    SetStr(o, L"title", e.title);
    SetStr(o, L"username", e.username);
    SetStr(o, L"password", e.password);
    SetStr(o, L"totp", e.totp);
    SetStr(o, L"notes", e.notes);
    o.SetNamedValue(L"urls", Strings(e.urls));
    o.SetNamedValue(L"tags", Strings(e.tags));
    JsonArray fields;
    for (const VaultField& f : e.fields) {
        JsonObject x;
        SetStr(x, L"name", f.name);
        SetStr(x, L"value", f.value);
        x.SetNamedValue(L"hidden", JsonValue::CreateBooleanValue(f.hidden));
        fields.Append(x);
    }
    o.SetNamedValue(L"fields", fields);
    o.SetNamedValue(L"favorite", JsonValue::CreateBooleanValue(e.favorite));
    WriteVaultLinks(o, e.links);
    SetNum(o, L"createdAt", double(e.createdAt));
    SetNum(o, L"updatedAt", double(e.updatedAt));
    return o;
}

VaultEntry VaultEntryFrom(const JsonObject& o)
{
    VaultEntry e;
    e.id = Str(o, L"id");
    e.title = Str(o, L"title");
    e.username = Str(o, L"username");
    e.password = Str(o, L"password");
    e.totp = Str(o, L"totp");
    e.notes = Str(o, L"notes");
    e.urls = StringsOf(o, L"urls");
    e.tags = StringsOf(o, L"tags");
    if (const auto v = o ? o.TryLookup(L"fields") : nullptr; v && v.ValueType() == json::JsonValueType::Array)
        for (const auto& f : v.GetArray())
            if (f.ValueType() == json::JsonValueType::Object) {
                const JsonObject x = f.GetObject();
                const auto hidden = x.TryLookup(L"hidden");
                e.fields.push_back({Str(x, L"name"), Str(x, L"value"), hidden && hidden.ValueType() == json::JsonValueType::Boolean && hidden.GetBoolean()});
            }
    const auto fav = o ? o.TryLookup(L"favorite") : nullptr;
    e.favorite = fav && fav.ValueType() == json::JsonValueType::Boolean && fav.GetBoolean();
    if (const auto v = o ? o.TryLookup(L"links") : nullptr) {
        if (v.ValueType() != json::JsonValueType::Array)
            e.links.emplace(); // validation rejects a malformed list rather than clearing it
        else
            for (const auto& item : v.GetArray()) {
                if (item.ValueType() != json::JsonValueType::Object) {
                    e.links.emplace();
                    break;
                }
                const auto link = item.GetObject();
                e.links.insert({Str(link, L"service"), Str(link, L"id")});
            }
    } else if (!Str(o, L"linkService").empty()) {
        e.links.insert({Str(o, L"linkService"), Str(o, L"linkId")});
    }
    e.createdAt = int64_t(Num(o, L"createdAt").value_or(0));
    e.updatedAt = int64_t(Num(o, L"updatedAt").value_or(0));
    return e;
}

std::wstring ValidateVaultEntry(const VaultEntry& e)
{
    if (e.title.empty() || e.title.size() > 200)
        return L"A title of 1 to 200 characters is required.";
    if (e.username.size() > 500 || e.password.size() > 4096 || e.notes.size() > 20000 || e.urls.size() > 20 || e.tags.size() > 30 || e.fields.size() > 50)
        return L"This item is too large.";
    for (const VaultField& f : e.fields)
        if (f.name.empty() || f.name.size() > 200 || f.value.size() > 20000)
            return L"Every extra field needs a name.";
    if (!e.totp.empty() && !ParseTotp(e.totp))
        return L"The one-time code key is not a Base32 secret or an otpauth:// link.";
    for (const auto& link : e.links)
        if ((link.service != L"claude" && link.service != L"codex" && link.service != L"antigravity") || link.id.empty())
            return L"Unknown linked service.";
    return {};
}

bool SameLogin(const VaultEntry& a, const VaultEntry& b)
{
    const std::wstring ua = a.urls.empty() ? L"" : Lower(a.urls.front()), ub = b.urls.empty() ? L"" : Lower(b.urls.front());
    return Lower(a.title) == Lower(b.title) && Lower(a.username) == Lower(b.username) && ua == ub;
}

std::wstring NewVaultId()
{
    GUID g{};
    CoCreateGuid(&g);
    wchar_t text[40];
    swprintf_s(text, L"%08lx-%04hx-%04hx-%02x%02x-%02x%02x%02x%02x%02x%02x", g.Data1, g.Data2, g.Data3, g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
               g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return text;
}

std::wstring GeneratePassword(const PasswordRecipe& r)
{
    auto strip = [&](std::wstring set) {
        if (r.avoidAmbiguous)
            std::erase_if(set, [](wchar_t c) { return wcschr(L"0O1lI|", c) != nullptr; });
        return set;
    };
    std::vector<std::wstring> sets;
    if (r.lower)
        sets.push_back(strip(L"abcdefghijklmnopqrstuvwxyz"));
    if (r.upper)
        sets.push_back(strip(L"ABCDEFGHIJKLMNOPQRSTUVWXYZ"));
    if (r.digits)
        sets.push_back(strip(L"0123456789"));
    if (r.symbols)
        sets.push_back(strip(L"!@#$%^&*()-_=+[]{};:,.?/~"));
    const int length = std::clamp(r.length, 4, 128);
    if (sets.empty() || int(sets.size()) > length)
        return {};
    std::wstring all;
    for (const auto& s : sets)
        all += s;
    std::wstring out;
    for (const auto& s : sets) // one of each
        out += s[Random(uint32_t(s.size()))];
    while (int(out.size()) < length)
        out += all[Random(uint32_t(all.size()))];
    for (size_t i = out.size() - 1; i > 0; --i) // Fisher–Yates
        std::swap(out[i], out[Random(uint32_t(i + 1))]);
    return out;
}

} // namespace vitro::accounts
