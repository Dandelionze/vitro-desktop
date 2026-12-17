// Checks the source-language fallback, a locale lookup, context fallback, the
// legacy Chinese data bridge and ICU message formatting. Run from the repository's test build so
// LocaleDir() can find locales/ by walking up.
#include "localization.h"
#include "localization_format.h"

#include <gtest/gtest.h>

#include <atomic>
#include <string>
#include <thread>
#include <vector>

using namespace vitro;

namespace {

TEST(LocalizationTest, FallbacksAndLegacyAliases)
{
    SetLanguage(L"en");
    EXPECT_EQ(std::wstring(Tr(L"Open")), L"Open") << "the English key is the fallback";
    EXPECT_EQ(std::wstring(Tr(L"设置")), L"Settings") << "legacy OS/data names still bridge to English";

    SetLanguage(L"zh-Hans");
    EXPECT_EQ(std::wstring(Tr(L"Open")), L"打开");
    EXPECT_EQ(std::wstring(Tr(L"Open", L"menu")), L"打开") << "an absent context falls back to the plain key";
    EXPECT_EQ(std::wstring(Tr(L"设置")), L"设置");
    EXPECT_EQ(TrMessage(L"{0, plural, one {# app} other {# apps}}", 2), L"2 个应用") << "a plural message reads the Chinese number form";

    SetLanguage(L"en");
    EXPECT_EQ(TrMessage(L"{0, plural, one {# app} other {# apps}}", 1), L"1 app") << "English plurals pick one";
    EXPECT_EQ(TrMessage(L"{0, plural, one {# app} other {# apps}}", 1234), L"1,234 apps") << "English plurals pick other and group digits";

    SetLanguage(L"xx-missing");
    EXPECT_EQ(std::wstring(Tr(L"Open")), L"Open") << "an unknown locale falls back to English";
}

TEST(LocalizationTest, PointerStabilityAcrossLanguageSwitches)
{
    SetLanguage(L"zh-Hans");
    const wchar_t* saved = Tr(L"Could not write {0}: {1} (error {2})");
    const std::wstring expected = saved;
    for (int i = 0; i < 50; ++i) {
        EXPECT_FALSE(SetLanguage(L"zh-Hans")) << "same-language application is a no-op";
        EXPECT_EQ(Tr(L"Could not write {0}: {1} (error {2})"), saved) << "no-op settings reuse the same immutable strings";
        SetLanguage(L"en");
        EXPECT_EQ(std::wstring(saved), expected) << "pointers remain valid after a language switch";
        SetLanguage(L"zh-Hans");
    }
}

TEST(LocalizationTest, ContextsMessagesAndSecurity)
{
    SetLanguage(L"x-test");
    EXPECT_EQ(std::wstring(Tr(L"Open")), L"Aç") << "non-Chinese resources load";
    EXPECT_EQ(std::wstring(Tr(L"Open", L"menu")), L"Menüyü aç") << "contexts survive legacy aliases";
    EXPECT_EQ(std::wstring(Tr(L"打开", L"menu")), L"Menüyü aç") << "contexts survive legacy aliases";
    EXPECT_EQ(std::wstring(Tr(L"Open", L"absent")), L"Aç") << "contexts fall back to base keys";
    EXPECT_EQ(std::wstring(Tr(L"Empty")), L"Empty") << "empty translations fall back";
    EXPECT_EQ(std::wstring(Tr(L"Nul")), L"Nul") << "embedded NUL translations fall back";
    EXPECT_EQ(TrMessage(L"Read {0}: {1, number}", L"file", 7), L"7 file") << "a translation may reorder arguments";
    EXPECT_EQ(TrMessage(L"{0} + {1}", L"a", L"b"), L"b et a") << "a translation may reorder text arguments";
    EXPECT_EQ(TrMessage(L"Dropped {0} and {1}", L"a", L"b"), L"only b") << "a translation may leave an argument out";
    EXPECT_EQ(TrMessage(L"Count {0, number}", 5), L"Count 5") << "a translation reading a number as text falls back";
    EXPECT_EQ(TrMessage(L"Value {0}", L"v"), L"Value v") << "a translation reading an argument not passed falls back";
    EXPECT_EQ(TrMessage(L"Share {0, number}", 5), L"Share 5") << "a number style (another C type) falls back";
    EXPECT_EQ(TrMessage(L"Broken {0}", L"v"), L"Broken v") << "a malformed translation falls back";
    EXPECT_EQ(TrMessage(L"{0, plural, one {# file} other {# files}}", 1), L"OTHER 1") << "a language ICU has no plural rules for uses other";
    EXPECT_EQ(TrMessage(L"{0, plural, one {# file} other {# files}}", 2), L"OTHER 2") << "plural branches work";
    EXPECT_EQ(TrMessage(L"Quoted '{0}' {0}", L"v"), L"{0} X v") << "apostrophes quote braces";
    EXPECT_EQ(TrMessage(L"Untranslated {0, number} and {1}", 3, L"x"), L"Untranslated 3 and x") << "an untranslated key formats in English";
    EXPECT_EQ(TrMessage(L"Wrong kind {0, number}", L"text"), L"Wrong kind {0, number}")
        << "an English message that does not fit its arguments comes back as is";
    EXPECT_EQ(TrMessage(L"Missing {1}", L"only one"), L"Missing {1}") << "an English message reading past its arguments comes back as is";

    SetLanguage(L"x-malformed");
    EXPECT_EQ(LanguageTag(), L"en") << "malformed resources do not retain a partial locale";
    EXPECT_EQ(std::wstring(Tr(L"Open")), L"Open") << "malformed resources do not retain a partial locale";

    SetLanguage(L"x-bom");
    EXPECT_EQ(std::wstring(Tr(L"Open")), L"BOM loaded") << "UTF-8 BOM resources load correctly";

    SetLanguage(L"../../x-test");
    EXPECT_EQ(LanguageTag(), L"en") << "language tags cannot traverse directories";

    SetLanguage(L"ZH-hans");
    EXPECT_EQ(LanguageTag(), L"zh-Hans") << "language tags and zh aliases are normalized";
}

TEST(LocalizationTest, MessageArguments)
{
    using localization::ArgKind;
    using Kinds = std::vector<ArgKind>;
    EXPECT_EQ(localization::MessageArgs(L"{0} and {1, number}"), Kinds({ArgKind::Text, ArgKind::Number}));
    EXPECT_EQ(localization::MessageArgs(L"{1}"), Kinds({ArgKind::Unused, ArgKind::Text})) << "a skipped index is unused";
    EXPECT_EQ(localization::MessageArgs(L"{0, plural, one {# in {1}} other {# in {1}}}"), Kinds({ArgKind::Number, ArgKind::Text}))
        << "arguments inside plural branches count";
    EXPECT_EQ(localization::MessageArgs(L"{0, select, on {On} other {Off}}"), Kinds({ArgKind::Text}));
    EXPECT_EQ(localization::MessageArgs(L"'{0}' and it''s"), Kinds()) << "quoted braces are text";
    EXPECT_EQ(localization::MessageArgs(L"{0, plural, one {'#'} other {#}}"), Kinds({ArgKind::Number})) << "a quoted # in a plural is text";
    EXPECT_FALSE(localization::MessageArgs(L"{0, number, integer}")) << "a style changes the value's C type";
    EXPECT_FALSE(localization::MessageArgs(L"{0, date}")) << "dates are not passed";
    EXPECT_FALSE(localization::MessageArgs(L"{name}")) << "named arguments are not passed";
    EXPECT_FALSE(localization::MessageArgs(L"{0, plural, one {x}}")) << "a plural needs other";
    EXPECT_FALSE(localization::MessageArgs(L"{0} and {0, number}")) << "one argument cannot be two kinds";
    EXPECT_FALSE(localization::MessageArgs(L"{0")) << "unbalanced braces";
    EXPECT_FALSE(localization::MessageArgs(L"}")) << "unbalanced braces";
    EXPECT_FALSE(localization::MessageArgs(L"{9} {10}")) << "at most indexes 0-9, and only 8 arguments";
    EXPECT_FALSE(localization::MessageArgs(
        L"{0, select, a {{0, select, a {{0, select, a {{0, select, a {{0, select, a {x} other {y}} other {y}} other {y}} other {y}} other {y}}"))
        << "nesting is bounded";
    EXPECT_TRUE(localization::MessageArgsMatch(L"{0} {1, number}", L"{1, number} {0}")) << "reordering is allowed";
    EXPECT_TRUE(localization::MessageArgsMatch(L"{0} {1}", L"{1}")) << "leaving an argument out is allowed";
    EXPECT_FALSE(localization::MessageArgsMatch(L"{0}", L"{0} {1}")) << "reading an argument not passed is not";
    EXPECT_FALSE(localization::MessageArgsMatch(L"{0, number}", L"{0}")) << "reading a number as text is not";
}

TEST(LocalizationTest, ConcurrentReadsAndLanguageSwitches)
{
    SetLanguage(L"en");
    std::atomic_bool good = true;
    std::atomic_bool ready = false;
    std::thread reader([&] {
        ready = true;
        for (int i = 0; i < 3000; ++i) {
            const std::wstring text = Tr(L"Open");
            if (text != L"Open" && text != L"打开" && text != L"Aç")
                good = false;
            if (TrMessage(L"Count {0, number}", 5) != L"Count 5")
                good = false;
        }
    });
    while (!ready)
        std::this_thread::yield();
    for (int i = 0; i < 1500; ++i)
        SetLanguage(i % 3 == 0 ? L"en" : i % 3 == 1 ? L"zh-Hans" : L"x-test");
    reader.join();
    EXPECT_TRUE(good) << "concurrent formatting and settings changes keep valid text";
}

} // namespace
