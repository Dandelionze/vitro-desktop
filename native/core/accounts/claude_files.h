// The Claude CLI's sign-in files (dev_docs/06): claudeAiOauth in <config>/.credentials.json and
// oauthAccount in .claude.json. With CLAUDE_CONFIG_DIR both live in that folder; otherwise the
// credentials are in ~/.claude and .claude.json in the home folder. Writes change only their key.
#pragma once

#include "accounts/account_common.h"

#include <filesystem>

namespace vitro::accounts::claude {

struct CliPaths {
    std::filesystem::path configDir, credentials, globalConfig;
    static CliPaths Resolve();
    static CliPaths ForConfigDir(const std::filesystem::path& dir);

    // nullptr when the file or key is absent; a Fail when the file cannot be read or parsed.
    Result<JsonObject> ReadOauth() const;
    Result<JsonObject> ReadAccount() const;
    Fail WriteOauth(const JsonObject& oauth) const;
    // nullptr removes the key.
    Fail WriteAccount(const JsonObject& account) const;
};

} // namespace vitro::accounts::claude
