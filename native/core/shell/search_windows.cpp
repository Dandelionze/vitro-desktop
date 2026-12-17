#include "shell/search_providers.h"
#include "shell/windows_search_service.h"

#ifndef DBINITCONSTANTS
#define DBINITCONSTANTS
#endif
#include <msdasc.h>
#include <oledb.h>
#include <winrt/base.h>

namespace vitro::filesearch {

std::wstring WindowsQuery(std::wstring_view text)
{
    std::wstring pattern;
    for (wchar_t c : text) {
        switch (c) {
        case L'\'': pattern += L"''"; break;
        case L'%': pattern += L"[%]"; break;
        case L'_': pattern += L"[_]"; break;
        case L'[': pattern += L"[[]"; break;
        case L'*': pattern += L'%'; break;
        case L'?': pattern += L'_'; break;
        default: pattern += c;
        }
    }
    return L"SELECT TOP " + std::to_wstring(kLimit) +
           L" System.ItemPathDisplay, System.FileAttributes FROM SystemIndex WHERE SCOPE='file:' AND System.FileName LIKE '%" + pattern + L"%'";
}

namespace {
struct FileRow {
    DBSTATUS pathStatus, attrStatus;
    wchar_t path[32768];
    ULONG attributes;
};

struct Accessor {
    winrt::com_ptr<IAccessor> api;
    HACCESSOR handle = 0;
    ~Accessor()
    {
        if (handle)
            api->ReleaseAccessor(handle, nullptr);
    }
};

Reply ReadRows(IRowset* rows, const Cancelled& cancelled)
{
    Accessor accessor;
    if (FAILED(rows->QueryInterface(IID_PPV_ARGS(accessor.api.put()))))
        return {};
    DBBINDING bindings[2]{};
    for (ULONG i = 0; i < 2; ++i) {
        auto& field = bindings[i];
        field.iOrdinal = i + 1;
        field.obValue = i ? offsetof(FileRow, attributes) : offsetof(FileRow, path);
        field.obStatus = i ? offsetof(FileRow, attrStatus) : offsetof(FileRow, pathStatus);
        field.dwPart = DBPART_VALUE | DBPART_STATUS;
        field.dwMemOwner = DBMEMOWNER_CLIENTOWNED;
        field.eParamIO = DBPARAMIO_NOTPARAM;
        field.cbMaxLen = i ? sizeof(ULONG) : sizeof(FileRow::path);
        field.wType = DBTYPE(i ? DBTYPE_UI4 : DBTYPE_WSTR);
    }
    if (accessor.api->CreateAccessor(DBACCESSOR_ROWDATA, 2, bindings, sizeof(FileRow), &accessor.handle, nullptr) != S_OK)
        return {};
    Reply result{Source::Windows};
    auto row = std::make_unique<FileRow>();
    while (!cancelled() && result.items.size() < kLimit) {
        DBCOUNTITEM count = 0;
        HROW entry{};
        HROW* buffer = &entry;
        HRESULT hr = rows->GetNextRows(0, 0, 1, &count, &buffer);
        if (FAILED(hr))
            return {};
        if (!count)
            break;
        hr = rows->GetData(entry, accessor.handle, row.get());
        rows->ReleaseRows(1, &entry, nullptr, nullptr, nullptr);
        if (FAILED(hr))
            return {};
        if (row->pathStatus == DBSTATUS_S_OK && LocalPath(row->path))
            result.items.push_back({row->path, row->attrStatus == DBSTATUS_S_OK && (row->attributes & FILE_ATTRIBUTE_DIRECTORY) != 0});
    }
    result.total = result.items.size();
    return result;
}
} // namespace

Reply QueryWindows(const std::wstring& text, const Cancelled& cancelled)
{
    // Never activate a stopped Windows Search service. Query only its existing file catalog.
    if (cancelled() || WindowsSearchStatus() != WindowsSearchState::Running)
        return {};
    winrt::com_ptr<IDataInitialize> init;
    winrt::com_ptr<IDBInitialize> db;
    winrt::com_ptr<IDBCreateSession> sessions;
    winrt::com_ptr<IDBCreateCommand> commands;
    winrt::com_ptr<ICommandText> command;
    winrt::com_ptr<IRowset> rows;
    if (FAILED(CoCreateInstance(__uuidof(MSDAINITIALIZE), nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(init.put()))) ||
        FAILED(init->GetDataSource(nullptr, CLSCTX_INPROC_SERVER, L"Provider=Search.CollatorDSO;Extended Properties='Application=Windows';",
                                   __uuidof(IDBInitialize), reinterpret_cast<IUnknown**>(db.put()))) ||
        FAILED(db->Initialize()) || FAILED(db->QueryInterface(IID_PPV_ARGS(sessions.put()))) ||
        FAILED(sessions->CreateSession(nullptr, __uuidof(IDBCreateCommand), reinterpret_cast<IUnknown**>(commands.put()))) ||
        FAILED(commands->CreateCommand(nullptr, __uuidof(ICommandText), reinterpret_cast<IUnknown**>(command.put()))) ||
        FAILED(command->SetCommandText(DBGUID_DEFAULT, WindowsQuery(text).c_str())))
        return {};

    if (auto props = command.try_as<ICommandProperties>()) {
        DBPROP timeout{};
        timeout.dwPropertyID = DBPROP_COMMANDTIMEOUT;
        timeout.dwOptions = DBPROPOPTIONS_OPTIONAL;
        timeout.vValue.vt = VT_I4;
        timeout.vValue.lVal = 2;
        DBPROPSET set{&timeout, 1, DBPROPSET_ROWSET};
        props->SetProperties(1, &set);
    }
    if (cancelled() || FAILED(command->Execute(nullptr, __uuidof(IRowset), nullptr, nullptr, reinterpret_cast<IUnknown**>(rows.put()))) || !rows)
        return {};
    return ReadRows(rows.get(), cancelled);
}
} // namespace vitro::filesearch
