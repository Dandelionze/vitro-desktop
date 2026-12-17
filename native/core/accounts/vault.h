// The password vault (dev_docs/06 §6): login items with any number of extra fields, a one-time code,
// tags, and links to the book's Claude, Codex and Antigravity accounts. Stored with the account book.
#pragma once

#include "accounts/account_common.h"

#include <set>
#include <vector>

namespace vitro::accounts {

struct VaultField {
    std::wstring name, value;
    bool hidden = false; // shown masked and copied like a password
    bool operator==(const VaultField&) const = default;
};

struct VaultLink {
    std::wstring service, id;
    auto operator<=>(const VaultLink&) const = default;
};
using VaultLinks = std::set<VaultLink>;

struct VaultEntry {
    std::wstring id, title, username, password, totp, notes;
    std::vector<std::wstring> urls, tags;
    std::vector<VaultField> fields;
    bool favorite = false;
    VaultLinks links;
    int64_t createdAt = 0, updatedAt = 0;
    bool operator==(const VaultEntry&) const = default;
};

void WriteVaultLinks(JsonObject& o, const VaultLinks& links);
JsonObject VaultEntryJson(const VaultEntry& e);
VaultEntry VaultEntryFrom(const JsonObject& o);
// Empty when valid; otherwise what is wrong (English).
std::wstring ValidateVaultEntry(const VaultEntry& e);
// Whether two entries are the same login (imports merge on this): title, username and first URL, case ignored.
bool SameLogin(const VaultEntry& a, const VaultEntry& b);
std::wstring NewVaultId();

struct PasswordRecipe {
    int length = 20;
    bool lower = true, upper = true, digits = true, symbols = true;
    bool avoidAmbiguous = true; // no 0O1lI|
};
// A random password with at least one character of each chosen set; empty when nothing is chosen.
std::wstring GeneratePassword(const PasswordRecipe& r);

} // namespace vitro::accounts
