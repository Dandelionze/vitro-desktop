// The settings app's snapshot requests (docs/SETTINGS-PROTOCOL.md, docs/SNAPSHOTS.md). Listing, taking,
// deleting and importing run here on the pipe's thread; checking and applying need the app catalog
// and the UI, so the UI thread runs them (WM_VITRO_SNAPSHOT) while this thread waits. None holds txn_:
// applying saves the settings through Modify on the UI thread.
#include "settings_server.h"

#include "log.h"
#include "snapshot_job.h"
#include "snapshot_store.h"
#include "utf8_util.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

namespace json = winrt::Windows::Data::Json;

namespace vitro {

namespace {

constexpr DWORD kCheckWaitMs = 30000;
constexpr DWORD kApplyWaitMs = 60000;

std::string Reply(const wchar_t* op, const wchar_t* message = nullptr)
{
    json::JsonObject o;
    o.SetNamedValue(L"op", json::JsonValue::CreateStringValue(op));
    if (message)
        o.SetNamedValue(L"message", json::JsonValue::CreateStringValue(message));
    return WideToUtf8(std::wstring(o.Stringify()));
}

json::JsonObject InfoJson(const SnapshotInfo& s)
{
    json::JsonObject e;
    e.SetNamedValue(L"id", json::JsonValue::CreateStringValue(s.id));
    e.SetNamedValue(L"name", json::JsonValue::CreateStringValue(s.name));
    e.SetNamedValue(L"automatic", json::JsonValue::CreateBooleanValue(s.automatic));
    e.SetNamedValue(L"created", json::JsonValue::CreateStringValue(s.created));
    e.SetNamedValue(L"settingsVersion", json::JsonValue::CreateNumberValue(s.settingsVersion));
    json::JsonArray files;
    for (const std::wstring& f : s.files)
        files.Append(json::JsonValue::CreateStringValue(f));
    e.SetNamedValue(L"files", files);
    e.SetNamedValue(L"shortcuts", json::JsonValue::CreateNumberValue(double(s.shortcuts.size())));
    return e;
}

std::string SnapshotReply(const std::optional<SnapshotInfo>& s, const wchar_t* failure)
{
    if (!s)
        return Reply(L"error", failure);
    json::JsonObject r;
    r.SetNamedValue(L"op", json::JsonValue::CreateStringValue(L"ok"));
    r.SetNamedValue(L"snapshot", InfoJson(*s));
    return WideToUtf8(std::wstring(r.Stringify()));
}

std::wstring StringOf(const json::JsonObject& o, const wchar_t* key)
{
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::String ? std::wstring(v.GetString()) : std::wstring();
}

bool BoolOf(const json::JsonObject& o, const wchar_t* key)
{
    const auto v = o.TryLookup(key);
    return v && v.ValueType() == json::JsonValueType::Boolean && v.GetBoolean();
}

} // namespace

std::optional<std::string> SettingsServer::HandleSnapshot(const std::wstring& op, const json::JsonObject& o)
{
    if (!op.starts_with(L"snapshot-"))
        return std::nullopt;
    SnapshotStore store(settingsPath_.empty() ? DataDirectory() : settingsPath_.substr(0, settingsPath_.find_last_of(L'\\')));
    if (op == L"snapshot-list") {
        json::JsonArray items;
        for (const SnapshotInfo& s : store.List())
            items.Append(InfoJson(s));
        json::JsonObject r;
        r.SetNamedValue(L"op", json::JsonValue::CreateStringValue(L"snapshots"));
        r.SetNamedValue(L"root", json::JsonValue::CreateStringValue(store.Root()));
        r.SetNamedValue(L"items", items);
        return WideToUtf8(std::wstring(r.Stringify()));
    }
    if (op == L"snapshot-create")
        return SnapshotReply(store.Create(StringOf(o, L"name"), false), L"could not take a snapshot");
    if (op == L"snapshot-delete")
        return store.Delete(StringOf(o, L"id")) ? Reply(L"ok") : Reply(L"error", L"unknown snapshot");
    if (op == L"snapshot-adopt")
        return SnapshotReply(store.Adopt(StringOf(o, L"folder")), L"not a snapshot");
    if (op != L"snapshot-check" && op != L"snapshot-apply")
        return Reply(L"error", L"unknown op");
    if (!host_)
        return Reply(L"error", L"no host window");
    auto job = std::make_shared<SnapshotJob>();
    job->kind = op == L"snapshot-apply" ? SnapshotJob::Kind::Apply : SnapshotJob::Kind::Check;
    job->id = StringOf(o, L"id");
    job->dropMissing = BoolOf(o, L"dropMissing");
    job->dropEmptyFolders = BoolOf(o, L"dropEmptyFolders");
    if (!job->done)
        return Reply(L"error", L"no event");
    auto handle = std::make_unique<SnapshotJobHandle>(job);
    if (!PostMessageW(host_, WM_VITRO_SNAPSHOT, 0, reinterpret_cast<LPARAM>(handle.get())))
        return Reply(L"error", L"the core is busy");
    (void)handle.release(); // RunSnapshotJob owns it now
    const HANDLE waits[]{job->done, quit_};
    const DWORD timeout = job->kind == SnapshotJob::Kind::Apply ? kApplyWaitMs : kCheckWaitMs;
    if (WaitForMultipleObjects(DWORD(std::size(waits)), waits, FALSE, timeout) != WAIT_OBJECT_0) {
        Log(L"pipe: %s did not finish in time", op.c_str());
        return Reply(L"error", L"the core did not answer in time");
    }
    return job->reply;
}

} // namespace vitro
