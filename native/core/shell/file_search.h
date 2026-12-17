// One background worker. Only the latest request may post a result.
#pragma once

#include <windows.h>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>

namespace vitro::filesearch {
struct Result {
    std::wstring path;
    bool folder = false;
};

enum class Source { Unavailable, Arke, Everything, Windows };

struct Reply {
    Source source = Source::Unavailable;
    std::vector<Result> items;
    uint64_t total = 0;
};

class FileSearch {
public:
    FileSearch(HWND notify, UINT message);
    ~FileSearch();
    uint32_t Query(std::wstring engine, std::wstring text);
    void Cancel();
    bool Take(uint32_t requestId, Reply& out);

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
} // namespace vitro::filesearch
