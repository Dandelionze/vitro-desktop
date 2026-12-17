// The settings app's widget requests (docs/SETTINGS-PROTOCOL.md): a widget's face as Core draws it, for
// the app's widgets page (dev_docs/06-core-previews.md), and a widget resized or removed from it (07).
// The UI thread does them (WM_VITRO_WIDGET_FACE, WM_VITRO_WIDGET_EDIT) while this thread waits. No
// settings change: no txn_.
#include "settings_server.h"

#include "base64.h"
#include "host_messages.h"
#include "log.h"
#include "ui/desktop_widgets.h"
#include "utf8_util.h"
#include "widget_edit_job.h"
#include "widget_face_job.h"

#include <winrt/Windows.Data.Json.h>
#include <winrt/Windows.Foundation.Collections.h>

#include <algorithm>
#include <optional>
#include <utility>
#include <vector>

namespace json = winrt::Windows::Data::Json;

namespace vitro {

namespace {

constexpr DWORD kFaceWaitMs = 5000;
constexpr double kMaxScale = 4;
constexpr size_t kMaxExamples = 16; // cities, devices, drives
constexpr size_t kMaxPngChars = 960 * 1024; // the settings app reads replies up to 1 MiB

std::string Reply(const wchar_t* op, const wchar_t* message = nullptr)
{
    json::JsonObject o;
    o.SetNamedValue(L"op", json::JsonValue::CreateStringValue(op));
    if (message)
        o.SetNamedValue(L"message", json::JsonValue::CreateStringValue(message));
    return WideToUtf8(std::wstring(o.Stringify()));
}

double NumberOf(const json::JsonObject& o, const wchar_t* key)
{
    return o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::Number ? o.GetNamedNumber(key) : 0;
}

std::wstring StringOf(const json::JsonObject& o, const wchar_t* key)
{
    return o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::String ? std::wstring(o.GetNamedString(key)) : std::wstring();
}

bool BoolOf(const json::JsonObject& o, const wchar_t* key)
{
    return o.HasKey(key) && o.GetNamedValue(key).ValueType() == json::JsonValueType::Boolean && o.GetNamedBoolean(key);
}

// The objects of `o`'s array `key`, at most `most` of them; nullopt when there is no such array.
std::optional<std::vector<json::JsonObject>> ObjectsOf(const json::JsonObject& o, const wchar_t* key, size_t most)
{
    if (!o.HasKey(key) || o.GetNamedValue(key).ValueType() != json::JsonValueType::Array)
        return std::nullopt;
    std::vector<json::JsonObject> out;
    for (const json::IJsonValue& v : o.GetNamedArray(key))
        if (v.ValueType() == json::JsonValueType::Object && out.size() < most)
            out.push_back(v.GetObject());
    return out;
}

BluetoothKind BluetoothKindOf(const std::wstring& name)
{
    static constexpr std::pair<const wchar_t*, BluetoothKind> kKinds[] = {{L"headset", BluetoothKind::Headset},   {L"gamepad", BluetoothKind::Gamepad},
                                                                          {L"keyboard", BluetoothKind::Keyboard}, {L"mouse", BluetoothKind::Mouse},
                                                                          {L"pen", BluetoothKind::Pen},           {L"phone", BluetoothKind::Phone}};
    for (const auto& [n, kind] : kKinds)
        if (name == n)
            return kind;
    return BluetoothKind::Other;
}

// widget-face's "example": what the settings app gives a preview in place of Core's own.
WidgetFaceExample ExampleOf(const json::JsonObject& request)
{
    WidgetFaceExample ex;
    if (!request.HasKey(L"example") || request.GetNamedValue(L"example").ValueType() != json::JsonValueType::Object)
        return ex;
    const json::JsonObject o = request.GetNamedObject(L"example");
    if (o.HasKey(L"cities") && o.GetNamedValue(L"cities").ValueType() == json::JsonValueType::Array)
        for (const json::IJsonValue& v : o.GetNamedArray(L"cities"))
            if (v.ValueType() == json::JsonValueType::String && ex.cities.size() < kMaxExamples)
                ex.cities.emplace_back(v.GetString());
    if (auto devices = ObjectsOf(o, L"bluetooth", kMaxExamples)) {
        ex.bluetooth.emplace();
        for (const json::JsonObject& d : *devices)
            ex.bluetooth->push_back({StringOf(d, L"name"), BluetoothKindOf(StringOf(d, L"kind")), std::clamp(int(NumberOf(d, L"percent")), 0, 100)});
    }
    if (auto drives = ObjectsOf(o, L"drives", kMaxExamples)) {
        ex.drives.emplace();
        for (const json::JsonObject& d : *drives) {
            const std::wstring letter = StringOf(d, L"letter");
            DriveSpace s{.letter = letter.empty() ? L'C' : letter[0],
                         .label = StringOf(d, L"label"),
                         .total = uint64_t(NumberOf(d, L"total")),
                         .free = uint64_t(NumberOf(d, L"free")),
                         .system = BoolOf(d, L"system"),
                         .removable = BoolOf(d, L"removable")};
            s.free = std::min(s.free, s.total);
            ex.drives->push_back(std::move(s));
        }
    }
    if (o.HasKey(L"bin") && o.GetNamedValue(L"bin").ValueType() == json::JsonValueType::Object) {
        const json::JsonObject bin = o.GetNamedObject(L"bin");
        ex.bin = RecycleBinSize{uint64_t(NumberOf(bin, L"bytes")), uint64_t(NumberOf(bin, L"items"))};
    }
    return ex;
}

} // namespace

// widget-resize and widget-remove: the widget saved at (display, col, row), as widgets.json has it.
std::string SettingsServer::EditWidget(const std::wstring& op, const json::JsonObject& o)
{
    auto job = std::make_shared<WidgetEditJob>();
    job->remove = op == L"widget-remove";
    job->display = StringOf(o, L"display");
    const double col = NumberOf(o, L"col"), row = NumberOf(o, L"row");
    if (job->display.empty() || col < 0 || row < 0 || col > 64 || row > 64)
        return Reply(L"error", L"display, col and row name the widget");
    job->col = int(col);
    job->row = int(row);
    if (!job->remove) {
        const double cols = NumberOf(o, L"cols"), rows = NumberOf(o, L"rows");
        if (cols < 1 || cols > kWidgetMaxCols || rows < 1 || rows > kWidgetMaxRows)
            return Reply(L"error", L"cols and rows must be within the widget grid");
        job->cols = int(cols);
        job->rows = int(rows);
    }
    if (!host_)
        return Reply(L"error", L"no host window");
    if (!job->finished)
        return Reply(L"error", L"no event");
    auto handle = std::make_unique<WidgetEditJobHandle>(job);
    if (!PostMessageW(host_, WM_VITRO_WIDGET_EDIT, 0, reinterpret_cast<LPARAM>(handle.get())))
        return Reply(L"error", L"the core is busy");
    (void)handle.release(); // RunWidgetEditJob owns it now
    const HANDLE waits[]{job->finished, quit_};
    if (WaitForMultipleObjects(DWORD(std::size(waits)), waits, FALSE, kFaceWaitMs) != WAIT_OBJECT_0)
        return Reply(L"error", L"the core did not answer in time");
    if (job->done)
        return Reply(L"ok");
    return Reply(L"error", job->remove ? L"no such widget" : L"no such widget, or no room for that size");
}

std::optional<std::string> SettingsServer::HandlePreview(const std::wstring& op, const json::JsonObject& o)
{
    if (op == L"widget-resize" || op == L"widget-remove")
        return EditWidget(op, o);
    if (op != L"widget-face")
        return std::nullopt;
    auto job = std::make_shared<WidgetFaceJob>();
    if (!DesktopWidgets::ParseKindName(std::wstring(o.GetNamedString(L"kind", L"")), job->kind))
        return Reply(L"error", L"unknown widget kind");
    const double cols = NumberOf(o, L"cols"), rows = NumberOf(o, L"rows"), scale = NumberOf(o, L"scale");
    if (cols < 1 || cols > kWidgetMaxCols || rows < 1 || rows > kWidgetMaxRows)
        return Reply(L"error", L"cols and rows must be within the widget grid");
    if (!(scale > 0 && scale <= kMaxScale))
        return Reply(L"error", L"scale must be above 0 and at most 4");
    job->cols = int(cols);
    job->rows = int(rows);
    job->scale = float(scale);
    job->darkInk = BoolOf(o, L"dark");
    job->example = ExampleOf(o);
    if (!host_)
        return Reply(L"error", L"no host window");
    if (!job->done)
        return Reply(L"error", L"no event");
    auto handle = std::make_unique<WidgetFaceJobHandle>(job);
    if (!PostMessageW(host_, WM_VITRO_WIDGET_FACE, 0, reinterpret_cast<LPARAM>(handle.get())))
        return Reply(L"error", L"the core is busy");
    (void)handle.release(); // RunWidgetFaceJob owns it now
    const HANDLE waits[]{job->done, quit_};
    if (WaitForMultipleObjects(DWORD(std::size(waits)), waits, FALSE, kFaceWaitMs) != WAIT_OBJECT_0) {
        Log(L"pipe: widget-face did not finish in time");
        return Reply(L"error", L"the core did not answer in time");
    }
    if (job->png.empty())
        return Reply(L"error", L"the face could not be drawn");
    std::string png = Base64(job->png);
    if (png.size() > kMaxPngChars)
        return Reply(L"error", L"the face is too large to send");
    json::JsonObject r;
    r.SetNamedValue(L"op", json::JsonValue::CreateStringValue(L"face"));
    r.SetNamedValue(L"png", json::JsonValue::CreateStringValue(Utf8ToWide(png)));
    return WideToUtf8(std::wstring(r.Stringify()));
}

} // namespace vitro
