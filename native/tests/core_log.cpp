#include "log.h"
#include "settings.h"

#include <gtest/gtest.h>
#include <windows.h>

#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>

namespace {

namespace fs = std::filesystem;

std::string ReadCoreLog()
{
    std::ifstream in(fs::path(vitro::DataDirectory()) / L"logs" / L"core.log", std::ios::binary);
    return in ? std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>()) : std::string();
}

TEST(CoreLogTest, KeepsLongLinesWhole)
{
    const std::wstring marker = L"core_log_long_" + std::to_wstring(GetCurrentProcessId()) + L"_";
    const std::wstring body(3000, L'x');
    vitro::Log(L"%s%s|end", marker.c_str(), body.c_str());
    ASSERT_TRUE(vitro::FlushLog(2000));
    const std::string expected = "core_log_long_" + std::to_string(GetCurrentProcessId()) + "_" + std::string(3000, 'x') + "|end";
    EXPECT_NE(ReadCoreLog().find(expected), std::string::npos) << "a line past the old 1024-character limit must reach the file whole";
}

TEST(CoreLogTest, WritesLevelLetterAndUtf8)
{
    const std::wstring marker = L"core_log_level_" + std::to_wstring(GetCurrentProcessId());
    vitro::LogAt(vitro::LogLevel::Warn, L"%s 栅栏", marker.c_str());
    vitro::LogAt(vitro::LogLevel::Error, L"%s error", marker.c_str());
    ASSERT_TRUE(vitro::FlushLog(2000));
    const std::string log = ReadCoreLog();
    const std::string narrow = "core_log_level_" + std::to_string(GetCurrentProcessId());
    EXPECT_NE(log.find("] W " + narrow + " \xE6\xA0\x85\xE6\xA0\x8F"), std::string::npos) << "warn line carries W and UTF-8 text";
    EXPECT_NE(log.find("] E " + narrow + " error"), std::string::npos) << "error line carries E";
}

TEST(CoreLogTest, NothingAfterShutdown)
{
    const std::wstring marker = L"core_log_after_shutdown_" + std::to_wstring(GetCurrentProcessId());
    vitro::Log(L"core_log: before shutdown");
    vitro::ShutdownLog();
    vitro::Log(L"%s", marker.c_str());
    EXPECT_FALSE(vitro::FlushLog(100));
    EXPECT_EQ(ReadCoreLog().find("core_log_after_shutdown_" + std::to_string(GetCurrentProcessId())), std::string::npos);
}

} // namespace
