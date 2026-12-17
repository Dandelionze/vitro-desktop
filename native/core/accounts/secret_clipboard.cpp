#include "accounts/secret_clipboard.h"

#include <windows.h>

#include <cstring>
#include <thread>

namespace vitro::accounts {
namespace {
bool OpenWithRetry()
{
    for (int i = 0; i < 10; ++i) {
        if (OpenClipboard(nullptr))
            return true;
        Sleep(20);
    }
    return false;
}

void SetDword(const wchar_t* format, DWORD value)
{
    const UINT id = RegisterClipboardFormatW(format);
    HGLOBAL mem = id ? GlobalAlloc(GMEM_MOVEABLE, sizeof(DWORD)) : nullptr;
    if (!mem)
        return;
    *static_cast<DWORD*>(GlobalLock(mem)) = value;
    GlobalUnlock(mem);
    if (!SetClipboardData(id, mem))
        GlobalFree(mem);
}
} // namespace

bool CopySecret(const std::wstring& text, unsigned clearAfterMs)
{
    if (!OpenWithRetry())
        return false;
    EmptyClipboard();
    const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL mem = GlobalAlloc(GMEM_MOVEABLE, bytes);
    bool ok = false;
    if (mem) {
        std::memcpy(GlobalLock(mem), text.c_str(), bytes);
        GlobalUnlock(mem);
        ok = SetClipboardData(CF_UNICODETEXT, mem) != nullptr;
        if (!ok)
            GlobalFree(mem);
    }
    // Windows' clipboard history and cloud clipboard leave these alone; so do most clipboard managers.
    SetDword(L"ExcludeClipboardContentFromMonitorProcessing", 0);
    SetDword(L"CanIncludeInClipboardHistory", 0);
    SetDword(L"CanUploadToCloudClipboard", 0);
    const DWORD sequence = GetClipboardSequenceNumber();
    CloseClipboard();
    if (ok && clearAfterMs) {
        std::thread([sequence, clearAfterMs] {
            Sleep(clearAfterMs);
            if (GetClipboardSequenceNumber() == sequence && OpenWithRetry()) {
                if (GetClipboardSequenceNumber() == sequence)
                    EmptyClipboard();
                CloseClipboard();
            }
        }).detach();
    }
    return ok;
}

} // namespace vitro::accounts
