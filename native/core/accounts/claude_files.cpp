#include "accounts/claude_files.h"

#include "accounts/json_text.h"
#include "utf8_util.h"

#include <windows.h>

namespace vitro::accounts::claude {
namespace fs = std::filesystem;

namespace {
std::wstring Env(const wchar_t* name)
{
    wchar_t buffer[32768];
    const DWORD n = GetEnvironmentVariableW(name, buffer, DWORD(std::size(buffer)));
    return n && n < std::size(buffer) ? std::wstring(buffer, n) : std::wstring();
}

Result<JsonObject> ReadKey(const fs::path& path, const wchar_t* key)
{
    std::string bytes;
    bool exists = false;
    if (!ReadFileBytes(path, bytes, exists))
        return Failure(FailKind::Invalid, L"cannot read " + path.wstring());
    if (!exists)
        return JsonObject{nullptr};
    const JsonObject root = ParseObject(bytes);
    if (!root)
        return Failure(FailKind::Invalid, path.filename().wstring() + L" is not valid JSON");
    return Obj(root, key);
}

Fail WriteKey(const fs::path& path, const char* key, const JsonObject& value)
{
    std::string bytes;
    bool exists = false;
    if (!ReadFileBytes(path, bytes, exists))
        return Failure(FailKind::Invalid, L"cannot read " + path.wstring());
    const auto next = value ? json_text::SetMember(bytes, key, ToUtf8(value)) : json_text::RemoveMember(bytes, key);
    if (!next)
        return Failure(FailKind::Invalid, path.filename().wstring() + L" is not valid JSON; left unchanged");
    if (exists && *next == bytes)
        return {};
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    if (!WriteFileAtomic(path, *next))
        return Failure(FailKind::Invalid, L"cannot write " + path.wstring() + L" (" + std::to_wstring(GetLastError()) + L")");
    return {};
}
} // namespace

CliPaths CliPaths::ForConfigDir(const fs::path& dir) { return {dir, dir / L".credentials.json", dir / L".claude.json"}; }

CliPaths CliPaths::Resolve()
{
    if (const std::wstring dir = Env(L"CLAUDE_CONFIG_DIR"); !dir.empty())
        return ForConfigDir(dir);
    const fs::path home = Env(L"USERPROFILE");
    return {home / L".claude", home / L".claude" / L".credentials.json", home / L".claude.json"};
}

Result<JsonObject> CliPaths::ReadOauth() const { return ReadKey(credentials, L"claudeAiOauth"); }
Result<JsonObject> CliPaths::ReadAccount() const { return ReadKey(globalConfig, L"oauthAccount"); }
Fail CliPaths::WriteOauth(const JsonObject& oauth) const { return WriteKey(credentials, "claudeAiOauth", oauth); }
Fail CliPaths::WriteAccount(const JsonObject& account) const { return WriteKey(globalConfig, "oauthAccount", account); }

} // namespace vitro::accounts::claude
