#include "ui/spotlight.h"

#include "localization.h"
#include "shell/windows_search_service.h"

namespace vitro {

void Spotlight::BuildSearchOptions()
{
    scroll_ = scrollTarget_ = 0;
    rows_.push_back({true, Tr(L"File search engine"), {}, -1, 0, {}});
    const auto add = [&](const wchar_t* key, const wchar_t* title, const wchar_t* hint) {
        if (key && engine_ == key)
            sel_ = int(rows_.size());
        results_.push_back({key ? Kind::Engine : Kind::EnableWindows, title, hint, {}, {}, key});
        rows_.push_back({false, {}, {}, int(results_.size()) - 1, 0, {}});
    };
    add(L"auto", Tr(L"Automatic"), L"Arke → Everything → Windows Search");
    add(L"arke", L"Arke", Tr(L"Requires the This PC index in Arke"));
    add(L"everything", L"Everything", Tr(L"Requires Everything with IPC enabled"));
    const auto state = filesearch::WindowsSearchStatus();
    add(L"windows", L"Windows Search",
        state == filesearch::WindowsSearchState::Running ? Tr(L"System index") :
        state == filesearch::WindowsSearchState::Stopped ? Tr(L"Service stopped") :
                                                           Tr(L"Service unavailable"));
    add(L"off", Tr(L"Off"), Tr(L"Skip file searches"));
    if (state == filesearch::WindowsSearchState::Stopped && (engine_ == L"windows" || engine_ == L"auto")) {
        rows_.push_back({true, Tr(L"Windows service"), {}, -1, 0, {}});
        add(nullptr, Tr(L"Enable Windows Search…"), Tr(L"Administrator approval required"));
    }
}

void Spotlight::ToggleSearchOptions()
{
    searchOptions_ = !searchOptions_;
    hover_ = -1;
    scroll_ = scrollTarget_ = 0;
    if (searchOptions_) {
        KillTimer(surface_.Hwnd(), kQueryTimer);
        if (fileSearch_)
            fileSearch_->Cancel();
        fileQuery_ = 0;
    } else if (scope_ == Scope::Files && query_.empty()) {
        scope_ = Scope::All;
    }
    Search();
    if (!searchOptions_)
        AskFiles();
    surface_.Invalidate();
}

void Spotlight::ChooseEngine(const std::wstring& engine)
{
    if (engine != engine_ && (!onSearchEngine || !onSearchEngine(engine))) {
        MessageBoxW(nullptr, Tr(L"Could not save the file search engine."), Tr(L"Spotlight"), MB_ICONWARNING);
        return;
    }
    SetSearchEngine(engine);
    if (!query_.empty()) {
        scope_ = Scope::Files;
        ToggleSearchOptions();
    }
}

} // namespace vitro
