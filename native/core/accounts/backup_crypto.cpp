#include "accounts/backup_crypto.h"

#include "utf8_util.h"

#include <bcrypt.h>

#include <vector>

namespace vitro::accounts {
namespace {
constexpr size_t kSaltBytes = 16, kNonceBytes = 12, kTagBytes = 16, kKeyBytes = 32;

std::vector<uint8_t> RandomBytes(size_t n)
{
    std::vector<uint8_t> out(n);
    BCryptGenRandom(nullptr, out.data(), ULONG(n), BCRYPT_USE_SYSTEM_PREFERRED_RNG);
    return out;
}

bool DeriveKey(std::wstring_view password, const std::vector<uint8_t>& salt, int iterations, uint8_t (&key)[kKeyBytes])
{
    std::string utf8 = WideToUtf8(password);
    const NTSTATUS s = BCryptDeriveKeyPBKDF2(BCRYPT_HMAC_SHA256_ALG_HANDLE, reinterpret_cast<PUCHAR>(utf8.data()), ULONG(utf8.size()),
                                             const_cast<PUCHAR>(salt.data()), ULONG(salt.size()), ULONGLONG(iterations), key, kKeyBytes, 0);
    SecureZeroMemory(utf8.data(), utf8.size());
    return BCRYPT_SUCCESS(s);
}

// AES-256-GCM over `data` in place; `tag` is written (encrypt) or checked (decrypt).
NTSTATUS Gcm(bool encrypt, const uint8_t (&key)[kKeyBytes], const std::vector<uint8_t>& nonce, std::vector<uint8_t>& data, uint8_t (&tag)[kTagBytes])
{
    BCRYPT_KEY_HANDLE handle = nullptr;
    NTSTATUS s = BCryptGenerateSymmetricKey(BCRYPT_AES_GCM_ALG_HANDLE, &handle, nullptr, 0, const_cast<PUCHAR>(key), kKeyBytes, 0);
    if (!BCRYPT_SUCCESS(s))
        return s;
    BCRYPT_AUTHENTICATED_CIPHER_MODE_INFO info;
    BCRYPT_INIT_AUTH_MODE_INFO(info);
    info.pbNonce = const_cast<PUCHAR>(nonce.data());
    info.cbNonce = ULONG(nonce.size());
    info.pbTag = tag;
    info.cbTag = kTagBytes;
    ULONG done = 0;
    std::vector<uint8_t> out(data.size());
    s = encrypt ? BCryptEncrypt(handle, data.data(), ULONG(data.size()), &info, nullptr, 0, out.data(), ULONG(out.size()), &done, 0) :
                  BCryptDecrypt(handle, data.data(), ULONG(data.size()), &info, nullptr, 0, out.data(), ULONG(out.size()), &done, 0);
    BCryptDestroyKey(handle);
    SecureZeroMemory(data.data(), data.size());
    data = std::move(out);
    return s;
}

std::vector<uint8_t> Bytes(const std::optional<std::string>& s) { return s ? std::vector<uint8_t>(s->begin(), s->end()) : std::vector<uint8_t>(); }

std::wstring Encode(const void* p, size_t n) { return Utf8ToWide(Base64UrlEncode(p, n)); }
} // namespace

Result<std::string> SealBackup(std::string_view plain, std::wstring_view password, int iterations)
{
    if (password.size() < 8)
        return Failure(FailKind::Invalid, L"Use a password of at least 8 characters.");
    const auto salt = RandomBytes(kSaltBytes), nonce = RandomBytes(kNonceBytes);
    uint8_t key[kKeyBytes]{}, tag[kTagBytes]{};
    if (!DeriveKey(password, salt, iterations, key))
        return Failure(FailKind::Invalid, L"Could not encrypt the backup.");
    std::vector<uint8_t> data(plain.begin(), plain.end());
    const NTSTATUS s = Gcm(true, key, nonce, data, tag);
    SecureZeroMemory(key, sizeof(key));
    if (!BCRYPT_SUCCESS(s))
        return Failure(FailKind::Invalid, L"Could not encrypt the backup.");
    JsonObject o;
    SetStr(o, L"format", kBackupFormat);
    SetNum(o, L"version", 1);
    SetStr(o, L"kdf", L"PBKDF2-SHA256");
    SetNum(o, L"iterations", iterations);
    SetStr(o, L"cipher", L"AES-256-GCM");
    SetStr(o, L"salt", Encode(salt.data(), salt.size()));
    SetStr(o, L"nonce", Encode(nonce.data(), nonce.size()));
    SetStr(o, L"tag", Encode(tag, sizeof(tag)));
    SetStr(o, L"data", Encode(data.data(), data.size()));
    return ToUtf8(o);
}

static bool IsBackupFormat(std::wstring_view format) { return format == kBackupFormat || format == L"atrium-account-backup"; }

bool IsSealedBackup(std::string_view text) { return IsBackupFormat(Str(ParseObject(text), L"format")); }

Result<std::string> OpenBackup(std::string_view envelope, std::wstring_view password)
{
    const JsonObject o = ParseObject(envelope);
    if (!IsBackupFormat(Str(o, L"format")) || Num(o, L"version").value_or(0) != 1 || Str(o, L"kdf") != L"PBKDF2-SHA256" || Str(o, L"cipher") != L"AES-256-GCM")
        return Failure(FailKind::Invalid, L"This is not a Vitro backup this version can read.");
    const int iterations = int(Num(o, L"iterations").value_or(0));
    const auto salt = Bytes(Base64UrlDecode(WideToUtf8(Str(o, L"salt"))));
    const auto nonce = Bytes(Base64UrlDecode(WideToUtf8(Str(o, L"nonce"))));
    const auto tagBytes = Bytes(Base64UrlDecode(WideToUtf8(Str(o, L"tag"))));
    auto data = Bytes(Base64UrlDecode(WideToUtf8(Str(o, L"data"))));
    if (iterations < 1000 || iterations > 10000000 || salt.size() != kSaltBytes || nonce.size() != kNonceBytes || tagBytes.size() != kTagBytes)
        return Failure(FailKind::Invalid, L"The backup file is damaged.");
    uint8_t key[kKeyBytes]{}, tag[kTagBytes]{};
    std::copy(tagBytes.begin(), tagBytes.end(), tag);
    if (!DeriveKey(password, salt, iterations, key))
        return Failure(FailKind::Invalid, L"The backup file is damaged.");
    const NTSTATUS s = Gcm(false, key, nonce, data, tag);
    SecureZeroMemory(key, sizeof(key));
    if (!BCRYPT_SUCCESS(s))
        return Failure(FailKind::Auth, L"Wrong password, or the backup file was changed.");
    return std::string(data.begin(), data.end());
}

} // namespace vitro::accounts
