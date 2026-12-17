// Files in and out of a fence. Dropped on it (from the desktop, File Explorer or another fence),
// they move into its folder, or are copied as Explorer would (FenceDropEffect), by the shell's
// own file operation (shell/fence_files). An item dragged out is an ordinary shell drag: where it
// lands (the desktop, a folder, another fence) moves or copies it.
#include "ui/fence_internal.h"

#include "log.h"
#include "shell/fence_files.h"

#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <algorithm>
#include <functional>

namespace vitro {

namespace {

constexpr UINT kMaxDropFiles = 4096;

std::vector<std::wstring> DropPaths(IDataObject* data)
{
    std::vector<std::wstring> paths;
    FORMATETC fe{CF_HDROP, nullptr, DVASPECT_CONTENT, -1, TYMED_HGLOBAL};
    STGMEDIUM sm{};
    if (!data || FAILED(data->GetData(&fe, &sm)))
        return paths;
    if (auto* drop = static_cast<HDROP>(GlobalLock(sm.hGlobal))) {
        const UINT count = std::min(DragQueryFileW(drop, 0xFFFFFFFF, nullptr, 0), kMaxDropFiles);
        for (UINT i = 0; i < count; ++i) {
            const UINT len = DragQueryFileW(drop, i, nullptr, 0);
            std::wstring p(len + 1, L'\0');
            if (len && DragQueryFileW(drop, i, p.data(), UINT(p.size())) == len) {
                p.resize(len);
                paths.push_back(std::move(p));
            }
        }
        GlobalUnlock(sm.hGlobal);
    }
    ReleaseStgMedium(&sm);
    return paths;
}

// What the fence asks of a drop and is told of it; the target itself knows nothing of fences.
struct DropHooks {
    std::function<std::wstring()> folder;                        // empty: it takes nothing now
    std::function<void(bool)> hover;                             // files it would take are over it, or no more
    std::function<void(std::vector<std::wstring>, bool)> drop;  // the files, copied (else moved)
};

struct FenceDropTarget : winrt::implements<FenceDropTarget, IDropTarget> {
    HWND hwnd;
    DropHooks hooks;
    winrt::com_ptr<IDropTargetHelper> helper; // the drag's picture over the fence, as over Explorer
    std::vector<std::wstring> paths;
    std::wstring folder;
    bool sameVolume = false, already = false;

    FenceDropTarget(HWND h, DropHooks f) : hwnd(h), hooks(std::move(f))
    {
        CoCreateInstance(CLSID_DragDropHelper, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(helper.put()));
    }

    DWORD Effect(DWORD keys, DWORD allowed) const
    {
        return paths.empty() || folder.empty() ? DROPEFFECT_NONE : FenceDropEffect(keys, sameVolume, already, allowed);
    }

    HRESULT __stdcall DragEnter(IDataObject* data, DWORD keys, POINTL pt, DWORD* effect) override
    {
        folder = hooks.folder();
        paths = folder.empty() ? std::vector<std::wstring>{} : DropPaths(data);
        sameVolume = !paths.empty() && SameVolume(paths.front(), folder);
        already = AllDirectlyIn(paths, folder);
        *effect = Effect(keys, *effect);
        if (helper) {
            POINT p{pt.x, pt.y};
            helper->DragEnter(hwnd, data, &p, *effect);
        }
        hooks.hover(*effect != DROPEFFECT_NONE);
        return S_OK;
    }

    HRESULT __stdcall DragOver(DWORD keys, POINTL pt, DWORD* effect) override
    {
        *effect = Effect(keys, *effect);
        if (helper) {
            POINT p{pt.x, pt.y};
            helper->DragOver(&p, *effect);
        }
        return S_OK;
    }

    HRESULT __stdcall DragLeave() override
    {
        if (helper)
            helper->DragLeave();
        paths.clear();
        hooks.hover(false);
        return S_OK;
    }

    HRESULT __stdcall Drop(IDataObject* data, DWORD keys, POINTL pt, DWORD* effect) override
    {
        *effect = Effect(keys, *effect);
        if (helper) {
            POINT p{pt.x, pt.y};
            helper->Drop(data, &p, *effect);
        }
        hooks.hover(false);
        if (*effect != DROPEFFECT_NONE)
            hooks.drop(std::move(paths), *effect == DROPEFFECT_COPY);
        paths.clear();
        return S_OK;
    }
};

} // namespace

void DesktopFences::AttachDrop(Box& b)
{
    if (!oleReady_ || !b.surface || b.dropTarget)
        return;
    Box* target = &b;
    DropHooks hooks;
    hooks.folder = [this, target] { return Has(target) && !target->missing ? target->data.folder : std::wstring(); };
    hooks.hover = [this, target](bool on) {
        if (!Has(target) || target->dropHover == on)
            return;
        target->dropHover = on;
        target->surface->Invalidate();
    };
    hooks.drop = [this, target](std::vector<std::wstring> paths, bool copy) {
        if (!Has(target))
            return;
        Log(L"fences: %zu item(s) dropped on one", paths.size());
        transfers_.IntoFolder(std::move(paths), target->data.folder, copy, target->surface->Hwnd());
    };
    b.dropTarget = winrt::make<FenceDropTarget>(b.surface->Hwnd(), std::move(hooks));
    if (FAILED(RegisterDragDrop(b.surface->Hwnd(), b.dropTarget.get()))) {
        Log(L"fences: no drop target");
        b.dropTarget = nullptr;
    }
}

void DesktopFences::DetachDrop(Box& b)
{
    if (b.dropTarget && b.surface)
        RevokeDragDrop(b.surface->Hwnd());
    b.dropTarget = nullptr;
}

void DesktopFences::DragOut(Box& b, size_t item)
{
    if (item >= b.order.size())
        return;
    const std::wstring path = b.items[b.order[item]].path;
    winrt::com_ptr<IShellItem> shellItem;
    winrt::com_ptr<IDataObject> data;
    if (FAILED(SHCreateItemFromParsingName(path.c_str(), nullptr, IID_PPV_ARGS(shellItem.put()))) ||
        FAILED(shellItem->BindToHandler(nullptr, BHID_DataObject, IID_PPV_ARGS(data.put())))) {
        Log(L"fences: an item could not be dragged");
        return;
    }
    DWORD effect = DROPEFFECT_NONE;
    Box* source = &b;
    // The shell's drag: its picture, its default source; a modal loop until the drop.
    SHDoDragDrop(b.surface->Hwnd(), data.get(), nullptr, DROPEFFECT_COPY | DROPEFFECT_MOVE | DROPEFFECT_LINK, &effect);
    if (Has(source) && source->surface)
        source->surface->Invalidate();
}

} // namespace vitro
