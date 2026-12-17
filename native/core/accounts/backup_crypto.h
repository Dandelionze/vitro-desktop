// Password-protected backups of the account book (dev_docs/06 §7): PBKDF2-SHA256 derives an AES-256-GCM
// key from the password; the file is a small JSON envelope around the encrypted JSON. Windows CNG only.
#pragma once

#include "accounts/account_common.h"

#include <string>

namespace vitro::accounts {

inline constexpr wchar_t kBackupFormat[] = L"vitro-account-backup";
inline constexpr int kBackupIterations = 600000;

// The envelope (UTF-8 JSON) holding `plain` encrypted with `password`.
Result<std::string> SealBackup(std::string_view plain, std::wstring_view password, int iterations = kBackupIterations);
// Whether `text` is such an envelope.
bool IsSealedBackup(std::string_view text);
// The plain text inside; FailKind::Auth when the password is wrong or the file was changed.
Result<std::string> OpenBackup(std::string_view envelope, std::wstring_view password);

} // namespace vitro::accounts
