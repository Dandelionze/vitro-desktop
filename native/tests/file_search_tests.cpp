#include "shell/search_providers.h"

#include <gtest/gtest.h>

#include <winrt/base.h>
#include <cstring>
#include <iostream>
#include <string>
#include <vector>

namespace vitro::filesearch {
namespace {
bool Active() { return false; }
std::wstring calls;

Reply ArkeDown(const std::wstring&, const Cancelled&)
{
    calls += L'A';
    return {};
}

Reply EverythingEmpty(const std::wstring&, const Cancelled&)
{
    calls += L'E';
    return {Source::Everything, {}, 0};
}

Reply WindowsHit(const std::wstring&, const Cancelled&)
{
    calls += L'W';
    return {Source::Windows, {{L"C:\\test\\report.pdf", false}}, 1};
}

TEST(FileSearchTest, AutomaticStopsAtEmptySuccess)
{
    calls.clear();
    EXPECT_EQ(Search(L"auto", L"report", Active, {ArkeDown, EverythingEmpty, WindowsHit}).source, Source::Everything);
    EXPECT_EQ(calls, L"AE");
    calls.clear();
    const auto broken = [](const std::wstring&, const Cancelled&) -> Reply { throw winrt::hresult_error(E_FAIL); };
    EXPECT_EQ(Search(L"auto", L"report", Active, {broken, EverythingEmpty, WindowsHit}).source, Source::Everything);
    EXPECT_EQ(calls, L"E");
}

TEST(FileSearchTest, WindowsOnlyWhenBothAreUnavailable)
{
    calls.clear();
    EXPECT_EQ(Search(L"auto", L"abc", Active, {ArkeDown, ArkeDown, WindowsHit}).source, Source::Windows);
    EXPECT_EQ(calls, L"AAW");
}

TEST(FileSearchTest, ExplicitOffAndStale)
{
    const Providers providers{ArkeDown, EverythingEmpty, WindowsHit};
    calls.clear();
    EXPECT_EQ(Search(L"arke", L"x", Active, providers).source, Source::Unavailable);
    EXPECT_EQ(calls, L"A");
    EXPECT_EQ(Search(L"windows", L"x", Active, providers).source, Source::Windows);
    EXPECT_EQ(calls, L"AW");
    calls.clear();
    Search(L"off", L"x", Active, providers);
    Search(L"auto", L"", Active, providers);
    Search(L"auto", L"x", [] { return true; }, providers);
    EXPECT_TRUE(calls.empty());
    Search(L"auto", L"x", [] { return !calls.empty(); }, providers);
    EXPECT_EQ(calls, L"A");
}

TEST(FileSearchTest, ArkeReply)
{
    auto reply = ParseArke(
        R"({"v":1,"hits":[{"path":"D:\\demo\\预算","is_dir":true},{"path":"C:\\demo.txt","is_dir":false},{"path":"http://example.org","is_dir":false}]})");
    ASSERT_EQ(reply.source, Source::Arke);
    ASSERT_EQ(reply.items.size(), 2u);
    EXPECT_EQ(reply.items[0].path, L"D:\\demo\\预算");
    EXPECT_TRUE(reply.items[0].folder);
    EXPECT_FALSE(reply.items[1].folder);
    EXPECT_EQ(ParseArke(R"({"v":1,"hits":[]})").source, Source::Arke);
    for (const auto* bad : {"", "{}", R"({"v":1,"error":{"code":"unavailable"}})", R"({"v":1,"hits":[{}]})", R"({"v":2,"hits":[]})"})
        EXPECT_EQ(ParseArke(bad).source, Source::Unavailable);
}

TEST(FileSearchTest, EverythingUnicodeAndBounds)
{
    const wchar_t names[] = L"test\0D:\\demo";
    // Seven DWORDs in the list header, three per result.
    DWORD wire[] = {1, 0, 1, 1, 0, 1, 0, 1, 40, 50};
    std::vector<std::byte> data(sizeof(wire) + sizeof(names));
    memcpy(data.data(), wire, sizeof(wire));
    memcpy(data.data() + sizeof(wire), names, sizeof(names));
    auto reply = ParseEverything(data);
    ASSERT_EQ(reply.source, Source::Everything);
    ASSERT_EQ(reply.items.size(), 1u);
    EXPECT_EQ(reply.items[0].path, L"D:\\demo\\test");
    EXPECT_TRUE(reply.items[0].folder);
    data[32] = std::byte{41};
    EXPECT_EQ(ParseEverything(data).source, Source::Unavailable);
    data[32] = std::byte{40};
    data.pop_back();
    EXPECT_EQ(ParseEverything(data).source, Source::Unavailable);
    EXPECT_EQ(ParseEverything({}).source, Source::Unavailable);
}

// Private message-only fixture. Never register Everything's public class or contact a real instance.
LRESULT CALLBACK TestSearchServer(HWND window, UINT msg, WPARAM w, LPARAM l)
{
    if (msg == WM_USER)
        return w == 401 && l == 0;
    if (msg != WM_COPYDATA)
        return DefWindowProcW(window, msg, w, l);
    const auto& request = *reinterpret_cast<const COPYDATASTRUCT*>(l);
    const wchar_t query[] = L"预算";
    DWORD fields[5]{};
    if (request.dwData != 2 || request.cbData != sizeof(fields) + sizeof(query))
        return FALSE;
    memcpy(fields, request.lpData, sizeof(fields));
    const auto receiver = reinterpret_cast<HWND>(w);
    if (fields[0] != HandleToULong(receiver) || fields[2] || fields[3] || fields[4] != 200 ||
        memcmp(static_cast<const std::byte*>(request.lpData) + sizeof(fields), query, sizeof(query)) != 0)
        return FALSE;

    const wchar_t names[] = L"预算.pdf\0D:\\demo";
    const DWORD wire[] = {0, 1, 1, 0, 1, 1, 0, 0, 40, 40 + sizeof(L"预算.pdf")};
    std::byte bytes[sizeof(wire) + sizeof(names)]{};
    memcpy(bytes, wire, sizeof(wire));
    memcpy(bytes + sizeof(wire), names, sizeof(names));
    COPYDATASTRUCT answer{fields[1], sizeof(bytes), bytes};
    return SendMessageW(receiver, WM_COPYDATA, WPARAM(window), LPARAM(&answer));
}

TEST(FileSearchTest, EverythingWindowRoundTrip)
{
    WNDCLASSW wc{};
    wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpfnWndProc = TestSearchServer;
    wc.lpszClassName = L"VitroFileSearchFixture";
    ASSERT_NE(RegisterClassW(&wc), 0);
    HWND window = CreateWindowExW(0, wc.lpszClassName, nullptr, 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    ASSERT_NE(window, nullptr);
    const auto reply = QueryEverythingWindow(window, L"预算", Active);
    EXPECT_EQ(QueryEverythingWindow(window, L"预算", [] { return true; }).source, Source::Unavailable);
    DestroyWindow(window);
    UnregisterClassW(wc.lpszClassName, wc.hInstance);
    ASSERT_EQ(reply.source, Source::Everything);
    ASSERT_EQ(reply.items.size(), 1u);
    EXPECT_EQ(reply.items.front().path, L"D:\\demo\\预算.pdf");
    EXPECT_FALSE(reply.items.front().folder);
}

TEST(FileSearchTest, WindowsRestrictsScopeAndEscapesPatterns)
{
    const auto sql = WindowsQuery(L"报告'_%[?*");
    EXPECT_NE(sql.find(L"TOP 200 "), std::wstring::npos);
    EXPECT_NE(sql.find(L"SCOPE='file:'"), std::wstring::npos);
    EXPECT_NE(sql.find(L"LIKE '%报告''[_][%][[]_%%'"), std::wstring::npos);
}

TEST(FileSearchTest, CancelDiscardsCompletedAndPendingRequests)
{
    HWND receiver = CreateWindowExW(0, L"STATIC", L"", 0, 0, 0, 0, 0, HWND_MESSAGE, nullptr, nullptr, nullptr);
    ASSERT_NE(receiver, nullptr);
    FileSearch worker(receiver, WM_APP);
    const auto id = worker.Query(L"off", L"cancel");
    worker.Cancel();
    Reply reply;
    EXPECT_FALSE(worker.Take(id, reply));
    const auto latest = worker.Query(L"off", L"final");
    MSG message{};
    const auto deadline = GetTickCount64() + 2000;
    while (GetTickCount64() < deadline) {
        if (PeekMessageW(&message, receiver, WM_APP, WM_APP, PM_REMOVE) && message.wParam == latest)
            break;
        MsgWaitForMultipleObjectsEx(0, nullptr, 50, QS_POSTMESSAGE, MWMO_INPUTAVAILABLE);
    }
    EXPECT_EQ(message.wParam, latest);
    EXPECT_TRUE(worker.Take(latest, reply));
    DestroyWindow(receiver);
    EXPECT_FALSE(worker.Take(latest, reply));
}

// Run explicitly on a host with existing providers. Never print paths or queries.
TEST(FileSearchTest, DISABLED_LiveLatency)
{
    for (auto engine : {L"arke", L"everything", L"windows", L"auto"}) {
        for (const auto* text : {L"test", L"预算", L"doc", L"vitro-nomatch-91384", L"test"}) {
            const auto begin = GetTickCount64();
            auto reply = Search(engine, text, Active);
            std::cout << winrt::to_string(engine) << " source=" << int(reply.source) << " hits=" << reply.items.size() << " ms=" << GetTickCount64() - begin
                      << "\n";
            EXPECT_LE(reply.items.size(), kLimit);
        }
    }
}
} // namespace
} // namespace vitro::filesearch
