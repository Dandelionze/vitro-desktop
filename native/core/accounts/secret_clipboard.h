// Copying a password or code from the vault (dev_docs/06 §6): kept out of Windows' clipboard history and
// cloud clipboard, and cleared after a while unless something else was copied since.
#pragma once

#include <string>

namespace vitro::accounts {

inline constexpr unsigned kClipboardClearMs = 30000;

// True when the text is on the clipboard. `clearAfterMs` 0 keeps it.
bool CopySecret(const std::wstring& text, unsigned clearAfterMs = kClipboardClearMs);

} // namespace vitro::accounts
