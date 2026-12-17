// Locale tags and the arguments of an ICU MessageFormat message: shared by the runtime and its tests.
#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace vitro::localization {

inline bool ValidTag(std::wstring_view tag)
{
    if (tag.empty() || tag.size() > 32 || tag.front() == L'-' || tag.back() == L'-')
        return false;
    bool separator = false;
    for (wchar_t ch : tag) {
        if (((ch < L'a' || ch > L'z') && (ch < L'A' || ch > L'Z') && (ch < L'0' || ch > L'9') && ch != L'-') || (ch == L'-' && separator))
            return false;
        separator = ch == L'-';
    }
    return true;
}

// What a message argument holds: text ({0}, {0, select, ...}) or a number ({0, number},
// {0, plural, ...}, {0, selectordinal, ...}). Unused marks an index the message skips.
enum class ArgKind { Unused, Text, Number };

inline constexpr size_t kMaxMessageArgs = 8;

namespace detail {

// A small reader of ICU MessageFormat (apostrophe mode DOUBLE_OPTIONAL, as ICU's default) that
// lists the arguments a message reads. ICU checks the full syntax; this only has to find every
// argument, its index and its kind, and turn down the forms Vitro does not pass values for.
class MessageScanner {
public:
    explicit MessageScanner(std::wstring_view text) : text_(text) {}

    std::optional<std::vector<ArgKind>> Scan()
    {
        if (!Message(0, false) || pos_ != text_.size())
            return std::nullopt;
        return kinds_;
    }

private:
    static constexpr int kMaxDepth = 4;

    static bool Space(wchar_t ch) { return ch == L' ' || ch == L'\t' || ch == L'\r' || ch == L'\n'; }
    static bool Letter(wchar_t ch) { return (ch >= L'a' && ch <= L'z') || (ch >= L'A' && ch <= L'Z'); }
    static bool Digit(wchar_t ch) { return ch >= L'0' && ch <= L'9'; }

    void SkipSpace()
    {
        while (pos_ < text_.size() && Space(text_[pos_]))
            ++pos_;
    }

    std::wstring_view Word()
    {
        const size_t start = pos_;
        while (pos_ < text_.size() && (Letter(text_[pos_]) || Digit(text_[pos_]) || text_[pos_] == L'=' || text_[pos_] == L'_'))
            ++pos_;
        return text_.substr(start, pos_ - start);
    }

    bool Expect(wchar_t ch)
    {
        SkipSpace();
        if (pos_ >= text_.size() || text_[pos_] != ch)
            return false;
        ++pos_;
        return true;
    }

    bool Record(size_t index, ArgKind kind)
    {
        if (index >= kMaxMessageArgs)
            return false;
        if (kinds_.size() <= index)
            kinds_.resize(index + 1, ArgKind::Unused);
        if (kinds_[index] != ArgKind::Unused && kinds_[index] != kind)
            return false;
        kinds_[index] = kind;
        return true;
    }

    // Text up to the end, or up to the '}' that closes a sub-message (left unread).
    bool Message(int depth, bool inPlural)
    {
        if (depth > kMaxDepth)
            return false;
        while (pos_ < text_.size()) {
            const wchar_t ch = text_[pos_];
            if (ch == L'\'') {
                if (!Apostrophe(inPlural))
                    return false;
            } else if (ch == L'{') {
                ++pos_;
                if (!Argument(depth))
                    return false;
            } else if (ch == L'}') {
                return depth > 0;
            } else {
                ++pos_;
            }
        }
        return depth == 0;
    }

    // '' is one apostrophe; '{', '}', '|' and, in a plural, '#' start quoted text up to the
    // next single apostrophe; any other apostrophe is itself.
    bool Apostrophe(bool inPlural)
    {
        ++pos_;
        if (pos_ < text_.size() && text_[pos_] == L'\'') {
            ++pos_;
            return true;
        }
        if (pos_ >= text_.size())
            return true;
        const wchar_t next = text_[pos_];
        const bool quotes = next == L'{' || next == L'}' || next == L'|' || (inPlural && next == L'#');
        if (!quotes)
            return true;
        while (pos_ < text_.size()) {
            if (text_[pos_] == L'\'') {
                if (pos_ + 1 < text_.size() && text_[pos_ + 1] == L'\'') {
                    pos_ += 2;
                    continue;
                }
                ++pos_;
                return true;
            }
            ++pos_;
        }
        return true; // ICU quotes to the end
    }

    // After '{': "n}", "n, number}", "n, plural|selectordinal|select, selectors}".
    bool Argument(int depth)
    {
        SkipSpace();
        const size_t start = pos_;
        while (pos_ < text_.size() && Digit(text_[pos_]))
            ++pos_;
        if (pos_ == start || pos_ - start > 1)
            return false; // named arguments and indexes past 9 are not used
        const size_t index = size_t(text_[start] - L'0');
        SkipSpace();
        if (pos_ < text_.size() && text_[pos_] == L'}') {
            ++pos_;
            return Record(index, ArgKind::Text);
        }
        if (!Expect(L','))
            return false;
        SkipSpace();
        const std::wstring_view type = Word();
        if (type == L"number") {
            if (!Expect(L'}'))
                return false; // a style (integer, percent, ...) would change the value's C type
            return Record(index, ArgKind::Number);
        }
        const bool plural = type == L"plural" || type == L"selectordinal";
        if (!plural && type != L"select")
            return false;
        if (!Record(index, plural ? ArgKind::Number : ArgKind::Text) || !Expect(L','))
            return false;
        bool other = false;
        for (;;) {
            SkipSpace();
            if (pos_ < text_.size() && text_[pos_] == L'}') {
                ++pos_;
                return other;
            }
            const std::wstring_view selector = Word();
            if (selector.empty() || selector.starts_with(L"offset"))
                return false;
            other = other || selector == L"other";
            if (!Expect(L'{') || !Message(depth + 1, plural) || !Expect(L'}'))
                return false;
        }
    }

    std::wstring_view text_;
    size_t pos_ = 0;
    std::vector<ArgKind> kinds_;
};

} // namespace detail

// The kind of every argument `text` reads, by index; nullopt when it is not a message Vitro
// can format (unbalanced braces, a named argument, a type or style other than those above).
inline std::optional<std::vector<ArgKind>> MessageArgs(std::wstring_view text) { return detail::MessageScanner(text).Scan(); }

// A translation may reorder and drop arguments but never read one the English message does not
// pass, nor read it as another kind: the values are passed as C varargs of that kind.
inline bool MessageArgsMatch(std::wstring_view source, std::wstring_view translated)
{
    const auto expected = MessageArgs(source), actual = MessageArgs(translated);
    if (!expected || !actual || actual->size() > expected->size())
        return false;
    for (size_t i = 0; i < actual->size(); ++i)
        if ((*actual)[i] != ArgKind::Unused && (*actual)[i] != (*expected)[i])
            return false;
    return true;
}

} // namespace vitro::localization
