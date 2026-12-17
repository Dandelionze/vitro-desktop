#include "notice_actions.h"
#include "shell/badge_apps.h"
#include "shell/messengers.h"
#include "shell/notification_listener.h"
#include "shell/task_rules.h"
#include "shell/tray_model.h"
#include "ui/notification_layout.h"

#include <gtest/gtest.h>
#include <windows.h>

#include <map>
#include <vector>

using namespace vitro;

namespace {

TEST(NoticeActionTest, MindSetUpdateOpensDownloadSection)
{
    static std::wstring page;
    NoticeActionEnv env;
    env.openSettings = [](const wchar_t* target) { page = target; };
    Notice notice;
    notice.action = L"settings:updates";
    EXPECT_TRUE(RunNoticeAction(env, notice));
    EXPECT_EQ(page, L"updates");
}

TEST(MessengersTest, ProgramAndNoticeRecognition)
{
    EXPECT_EQ(MessengerOfProgram(L"D:\\Download App\\Tencent\\Weixin\\Weixin.exe"), Messenger::WeChat) << "WeChat 4 by its program";
    EXPECT_EQ(MessengerOfProgram(L"C:\\Program Files (x86)\\Tencent\\TIM\\Bin\\TIM.exe"), Messenger::QQ) << "TIM recognized as QQ";
    EXPECT_EQ(MessengerOfNotice(L"windows", L"TIM", L"TIM"), Messenger::QQ) << "TIM notification recognized as QQ";
    EXPECT_EQ(MessengerOfProgram(L"c:\\program files\\wxwork\\WXWork.exe"), Messenger::WeCom) << "WeCom by its program";
    EXPECT_EQ(MessengerOfProgram(L"D:\\Tencent\\WXWorkLocalPro\\WXWorkLocalPro.exe"), Messenger::WeCom) << "WeCom private edition";
    EXPECT_EQ(MessengerOfProgram(L"DingTalk.exe"), Messenger::DingTalk) << "DingTalk by its file name";
    EXPECT_EQ(MessengerOfProgram(L"C:\\Windows\\explorer.exe"), Messenger::None) << "other programs are none of them";
    EXPECT_EQ(MessengerOfNotice(L"windows", L"QQ", L"QQ"), Messenger::QQ) << "QQ's Windows notification (AUMID QQ)";
    EXPECT_EQ(MessengerOfNotice(L"windows", L"\u9489\u9489", L""), Messenger::DingTalk) << "a notification by its shown name";
    EXPECT_EQ(MessengerOfNotice(L"windows", L"WeChat", L"Weixin.exe"), Messenger::WeChat);
    EXPECT_EQ(MessengerOfNotice(L"windows", L"Mail", L"microsoft.windowscommunicationsapps_8wekyb3d8bbwe!microsoft.windowslive.mail"), Messenger::None)
        << "other apps' notifications follow notifyListener";
    EXPECT_EQ(MessengerOfNotice(L"windows", L"QQ Music", L"QQMusic"), Messenger::None) << "a name only containing QQ is not QQ";
}

TEST(MessengersTest, MessengerAlertsAndMultiInstance)
{
    MessengerAlerts alerts;
    EXPECT_TRUE(alerts.Flash(Messenger::WeCom, 1000)) << "a first flash begins a burst";
    EXPECT_FALSE(alerts.Flash(Messenger::WeCom, 1500)) << "flashes within a burst add nothing";
    EXPECT_TRUE(alerts.Due(3000).empty()) << "nothing is due before the wait";
    auto due = alerts.Due(4000);
    ASSERT_EQ(due.size(), 1u) << "a burst with no card gets a plain one";
    EXPECT_EQ(due[0], Messenger::WeCom) << "a burst with no card gets a plain one";
    EXPECT_TRUE(alerts.Due(9000).empty()) << "once";
    EXPECT_FALSE(alerts.Flash(Messenger::WeCom, 9000)) << "a flash soon after the last is the same burst";
    EXPECT_TRUE(alerts.Flash(Messenger::WeCom, 30000)) << "after a quiet spell a new burst";
    alerts.Noticed(Messenger::WeCom, 31000);
    EXPECT_TRUE(alerts.Due(34000).empty()) << "a card with the text follows: no plain card";
    alerts.Noticed(Messenger::QQ, 50000);
    EXPECT_FALSE(alerts.Flash(Messenger::QQ, 52000)) << "QQ flashes do not synthesize textless notification cards";
    EXPECT_TRUE(alerts.Due(56000).empty()) << "a card just before the flash counts too";
    bool waiting = false;
    EXPECT_FALSE(alerts.Flash(Messenger::WeChat, 60000, 101));
    EXPECT_FALSE(alerts.Flash(Messenger::WeChat, 61000, 202));
    EXPECT_TRUE(alerts.Due(65000, &waiting).empty() && !waiting);
    EXPECT_TRUE(alerts.Flash(Messenger::DingTalk, 66000) && alerts.Due(67000, &waiting).empty() && waiting);
    alerts.Cancel(Messenger::DingTalk);
    EXPECT_TRUE(alerts.Due(70000, &waiting).empty() && !waiting);
    EXPECT_TRUE(alerts.Flash(Messenger::DingTalk, 71000));

    // Multi-instance isolation for apps that still use flash-only fallback cards.
    MessengerAlerts multi;
    EXPECT_TRUE(multi.Flash(Messenger::WeCom, 1000, 101) && multi.Flash(Messenger::WeCom, 1100, 202)) << "two WeCom PIDs begin independent flash bursts";
    multi.Noticed(Messenger::WeCom, 1200, 101);
    multi.Cancel(Messenger::WeCom, 303);
    const auto dueMulti = multi.DueInstances(5000);
    ASSERT_EQ(dueMulti.size(), 1u) << "noticed/cancel on PID 101 does not suppress PID 202";
    EXPECT_EQ(dueMulti[0], (MessengerAlerts::DueAlert{Messenger::WeCom, 202})) << "noticed/cancel on PID 101 does not suppress PID 202";
    MessengerAlerts qqFlashes;
    for (ULONGLONG now : {1000ull, 1500ull, 12000ull, 30000ull}) {
        EXPECT_TRUE(!qqFlashes.Flash(Messenger::QQ, now, 101) && !qqFlashes.Flash(Messenger::QQ, now, 202)) << "flashing QQ accounts do not arm fallback cards";
        EXPECT_TRUE(qqFlashes.DueInstances(now + 4000).empty()) << "repeated unread QQ flashes never create blank reminder cards";
    }
    EXPECT_TRUE(multi.Flash(Messenger::DingTalk, 10000, 111) && multi.Flash(Messenger::DingTalk, 10100, 222));
    multi.Cancel(Messenger::DingTalk, 111);
    const auto pending = multi.DueInstances(14000);
    ASSERT_EQ(pending.size(), 1u);
    EXPECT_EQ(pending[0], (MessengerAlerts::DueAlert{Messenger::DingTalk, 222}));

    Notice cardPid1{.source = L"dingtalk", .title = L"New message", .pid = 111};
    Notice cardPid2{.source = L"dingtalk", .title = L"New message", .pid = 222};
    const Notice withdrawPid1{.source = L"dingtalk", .title = L"New message", .unread = false, .pid = 111};
    EXPECT_TRUE(notification::WithdrawNotice(cardPid1, withdrawPid1)) << "matching PID withdraws notice";
    EXPECT_FALSE(notification::WithdrawNotice(cardPid2, withdrawPid1)) << "mismatched PID must not withdraw sibling account notice";
}

TEST(MessengersTest, TraeCnNoticeReusesProjectWindow)
{
    const auto id = FoldCase(L"ByteDance.TraeCN");
    const bool match = NoticeMatchesExecutable(id, LR"(C:\Apps\Trae CN\Trae CN.exe)");
    ASSERT_TRUE(match);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasAppWindow = match}, id), NoticeAppRoute::ShowAppWindow);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasTrayIcon = true, .trayFlashing = true, .hasAppWindow = match}, id), NoticeAppRoute::ShowAppWindow);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasMatchingTitleWindow = true, .hasAppWindow = match}, id), NoticeAppRoute::ActivateTitleWindow);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasTrayIcon = true}, id), NoticeAppRoute::ClickTrayIcon);
    EXPECT_EQ(ChooseNoticeAppRoute({}, id), NoticeAppRoute::ShellOpen);
    EXPECT_FALSE(NoticeMatchesExecutable(id, L"Trae.exe"));
    EXPECT_FALSE(NoticeMatchesExecutable(L"other.traecn", L"Trae CN.exe"));
    EXPECT_TRUE(NoticeMatchesExecutable(L"hyperdown", L"Hyperdown.exe"));
    EXPECT_TRUE(NoticeMatchesExecutable(L"msedge.userdata.profile1", LR"(C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe)"));
    EXPECT_TRUE(
        NoticeMatchesExecutable(L"microsoft.microsoftedge.stable_8wekyb3d8bbwe!app", LR"(C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe)"));
    EXPECT_FALSE(NoticeMatchesExecutable(L"msedge._crx_abcdefgh", LR"(C:\Program Files (x86)\Microsoft\Edge\Application\msedge.exe)"));
    EXPECT_TRUE(NoticeMatchesExecutable(L"chrome.userdata.default", LR"(C:\Program Files\Google\Chrome\Application\chrome.exe)"));
    EXPECT_FALSE(NoticeMatchesExecutable(L"chrome._crx_abcdefgh", LR"(C:\Program Files\Google\Chrome\Application\chrome.exe)"));
}

TEST(MessengersTest, NoticeRouting)
{
    EXPECT_EQ(ChooseNoticeAppRoute({.hasMatchingTitleWindow = true, .hasTrayIcon = true}), NoticeAppRoute::ActivateTitleWindow);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasTrayIcon = true, .trayFlashing = true, .hasAppWindow = true}), NoticeAppRoute::ClickTrayIcon);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasTrayIcon = true}), NoticeAppRoute::ClickTrayIcon);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasTrayIcon = true, .hasAppWindow = true}), NoticeAppRoute::ShowAppWindow);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasAppWindow = true, .isPackagedAumid = true}), NoticeAppRoute::ShowAppWindow);
    EXPECT_EQ(ChooseNoticeAppRoute({.isPackagedAumid = true}), NoticeAppRoute::ActivateAumid);
    EXPECT_EQ(ChooseNoticeAppRoute({}), NoticeAppRoute::ShellOpen);
    EXPECT_EQ(ChooseNoticeAppRoute({.hasMatchingTitleWindow = true, .openSystemNotificationCenter = true}), NoticeAppRoute::OpenSystemNotificationCenter);
    EXPECT_TRUE(ShouldOpenSystemNotificationCenter(L"windows", L"Microsoft.ScreenSketch_8wekyb3d8bbwe!App") &&
                ShouldOpenSystemNotificationCenter(L"windows", L"MicrosoftWindows.Client.CBS_cw5n1h2txyewy!ScreenClippingHost") &&
                !ShouldOpenSystemNotificationCenter(L"wechat", L"Microsoft.ScreenSketch_8wekyb3d8bbwe!App") &&
                !ShouldOpenSystemNotificationCenter(L"windows", L"Microsoft.WindowsStore_8wekyb3d8bbwe!App"))
        << "#179: snipping tool Windows toasts route to Windows notification center";
}

TEST(MessengersTest, OnlyTheLatestNotificationLookupMayPost)
{
    ToastRequests requests;
    const auto first = requests.Begin(1), other = requests.Begin(2), newer = requests.Begin(1);
    EXPECT_FALSE(requests.Finish(1, first));
    EXPECT_TRUE(requests.Finish(2, other));
    EXPECT_TRUE(requests.Finish(1, newer));
    EXPECT_FALSE(requests.Finish(1, newer));
    const auto pending = requests.Begin(3);
    requests.Cancel(3);
    const auto reused = requests.Begin(3);
    EXPECT_FALSE(requests.Finish(3, pending));
    EXPECT_TRUE(requests.Finish(3, reused));
}

TEST(MessengersTest, MsixNoticeMatching)
{
    EXPECT_EQ(ExtractPackageFamilyName(L"30904jthinking.EffishMail_vnfbjjvc1q4p6!App"), L"30904jthinking.effishmail_vnfbjjvc1q4p6")
        << "#160: ExtractPackageFamilyName extracts lowercase family from AUMID";
    EXPECT_EQ(ExtractPackageFamilyName(L"C:\\Program Files\\WindowsApps\\30904JThinking.EffishMail_0.2.6.0_x64__vnfbjjvc1q4p6\\EffishMail.exe"),
              L"30904jthinking.effishmail_vnfbjjvc1q4p6")
        << "#160: ExtractPackageFamilyName extracts lowercase family from WindowsApps exe";
    EXPECT_EQ(ExtractPackageFamilyName(L"D:\\Apps\\WindowsApps\\Foo.Bar_1.2.3_x64_res_pub\\app.exe"), L"foo.bar_pub")
        << "#160: ExtractPackageFamilyName skips version/arch/resource segments";
    EXPECT_TRUE(ExtractPackageFamilyName(L"NoUnderscore!App").empty() && ExtractPackageFamilyName(L"C:\\Program Files\\Vendor\\App.exe").empty())
        << "#160: ExtractPackageFamilyName rejects non-MSIX strings";

    Notice effish;
    effish.source = L"windows";
    effish.app = L"邮件鱼";
    effish.appId = L"30904jthinking.EffishMail_vnfbjjvc1q4p6!App";
    effish.action = L"app:30904jthinking.EffishMail_vnfbjjvc1q4p6!App";

    TrayIcon effishIcon;
    effishIcon.exe = L"c:\\program files\\windowsapps\\30904jthinking.effishmail_0.2.6.0_x64__vnfbjjvc1q4p6\\effishmail.exe";
    effishIcon.tip = L"";
    EXPECT_TRUE(TrayIconMatchesNotice(effishIcon, effish)) << "#160: localized EffishMail notice matches WindowsApps tray icon via package family";

    TrayIcon otherPublisherIcon;
    otherPublisherIcon.exe = L"c:\\program files\\windowsapps\\other.effishmail_0.2.6.0_x64__aaaaaaaaaaaaa\\effishmail.exe";
    EXPECT_FALSE(TrayIconMatchesNotice(otherPublisherIcon, effish)) << "#160: different MSIX package family does not match";

    Notice hostNotice;
    hostNotice.trayHostKey = L"host-1";
    TrayIcon hostIcon;
    hostIcon.hostKey = L"host-1";
    EXPECT_TRUE(TrayIconMatchesNotice(hostIcon, hostNotice)) << "#160: trayHostKey still matches hosted icon";
}

TEST(MessengersTest, WindowsBadgeLifetime)
{
    MessengerBadgeTracker chat;
    chat.OnMessage(Messenger::QQ, 11, 5);
    chat.OnMessage(Messenger::QQ, 11, 5);
    chat.OnMessage(Messenger::QQ, 22, 6);
    EXPECT_EQ(chat.Count(Messenger::QQ), 2);
    EXPECT_TRUE(chat.Withdraw(5));
    EXPECT_FALSE(chat.Withdraw(5));
    EXPECT_EQ(chat.Count(Messenger::QQ, 22), 1);
    chat.ClearOnForeground(Messenger::QQ, 22);
    EXPECT_FALSE(chat.Withdraw(6));

    AppBadgeTracker app;
    EXPECT_TRUE(app.OnFlash(BadgeApp::Claude, 1));
    EXPECT_FALSE(app.OnNotice(BadgeApp::Claude, 5, 7));
    EXPECT_FALSE(app.OnNotice(BadgeApp::Claude, 6, 7));
    EXPECT_TRUE(app.Withdraw(7));
    EXPECT_EQ(app.Count(BadgeApp::Claude), 0);
    EXPECT_FALSE(app.Withdraw(7));
    EXPECT_TRUE(app.OnNotice(BadgeApp::Claude, 100, 8));
    app.ClearOnForeground(BadgeApp::Claude);
    EXPECT_FALSE(app.Withdraw(8));
}

TEST(MessengersTest, NoticeSourceGate)
{
    const NoticeSourceSettings dingOnly{.notifyDingTalk = true};
    EXPECT_TRUE(NoticeSourceEnabled(L"dingtalk", Messenger::DingTalk, dingOnly)) << "DingTalk only: flash card enabled";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::DingTalk, dingOnly)) << "DingTalk only: Windows toast requires notifyListener";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::QQ, dingOnly)) << "DingTalk only: QQ toast disabled";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::None, dingOnly)) << "DingTalk only: generic Windows toast disabled";

    const NoticeSourceSettings dingAndQq{.notifyQQ = true, .notifyDingTalk = true};
    EXPECT_TRUE(NoticeSourceEnabled(L"dingtalk", Messenger::DingTalk, dingAndQq)) << "DingTalk + QQ: DingTalk flash card enabled";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::DingTalk, dingAndQq)) << "DingTalk + QQ: QQ never enables DingTalk Windows toasts";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::WeCom, dingAndQq)) << "DingTalk + QQ: QQ never enables WeCom Windows toasts";
    EXPECT_TRUE(NoticeSourceEnabled(L"windows", Messenger::QQ, dingAndQq)) << "DingTalk + QQ: QQ Windows toast enabled";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::None, dingAndQq)) << "DingTalk + QQ: generic Windows toast disabled";

    const NoticeSourceSettings dingAndListener{.notifyListener = true, .notifyDingTalk = true};
    EXPECT_TRUE(NoticeSourceEnabled(L"dingtalk", Messenger::DingTalk, dingAndListener)) << "DingTalk + notifyListener: DingTalk flash card enabled";
    EXPECT_TRUE(NoticeSourceEnabled(L"windows", Messenger::DingTalk, dingAndListener)) << "DingTalk + notifyListener: DingTalk Windows toast enabled";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::WeCom, dingAndListener)) << "DingTalk + notifyListener: WeCom Windows toast requires notifyWeCom";
    EXPECT_FALSE(NoticeSourceEnabled(L"windows", Messenger::QQ, dingAndListener)) << "DingTalk + notifyListener: QQ Windows toast requires notifyQQ";
    EXPECT_TRUE(NoticeSourceEnabled(L"windows", Messenger::None, dingAndListener)) << "DingTalk + notifyListener: generic Other apps enabled";

    const NoticeSourceSettings qqOnly{.notifyQQ = true};
    EXPECT_TRUE(NoticeSourceEnabled(L"windows", Messenger::QQ, qqOnly) && !NoticeSourceEnabled(L"windows", Messenger::WeChat, qqOnly) &&
                !NoticeSourceEnabled(L"windows", Messenger::Feishu, qqOnly) && !NoticeSourceEnabled(L"windows", Messenger::None, qqOnly))
        << "QQ only enables QQ Windows toasts";

    const NoticeSourceSettings feishuOnly{.notifyFeishu = true};
    EXPECT_TRUE(NoticeSourceEnabled(L"feishu", Messenger::Feishu, feishuOnly) && !NoticeSourceEnabled(L"windows", Messenger::Feishu, feishuOnly))
        << "Feishu dedicated source follows notifyFeishu without Windows toast leak";

    const NoticeSourceSettings listenerOnly{.notifyListener = true};
    EXPECT_FALSE(NoticeSourceEnabled(L"wechat", Messenger::WeChat, listenerOnly));
    EXPECT_TRUE(NoticeSourceEnabled(L"windows", Messenger::None, listenerOnly) && NoticeSourceEnabled(L"windows", Messenger::WeChat, listenerOnly) &&
                !NoticeSourceEnabled(L"windows", Messenger::Feishu, listenerOnly) && !NoticeSourceEnabled(L"windows", Messenger::QQ, listenerOnly))
        << "Other apps enables generic Windows toasts without bypassing per-messenger toggles";

    const NoticeSourceSettings barOff{.bar = false, .notifyListener = true, .notifyQQ = true};
    EXPECT_TRUE(NoticeSourceEnabled(L"vitro", Messenger::None, dingOnly) && !NoticeSourceEnabled(L"vitro", Messenger::None, barOff))
        << "vitro notices follow bar visibility";
}

TEST(MessengersTest, AllMessengersForegroundClearsBadges)
{
    MessengerBadgeTracker tracker;
    const Messenger all[] = {Messenger::WeChat, Messenger::QQ, Messenger::Feishu, Messenger::WeCom, Messenger::DingTalk};
    for (Messenger m : all)
        EXPECT_EQ(tracker.Count(m), 0) << "initial badge count is 0";

    // Messages arrive for all 5 messengers (both pid-attributed and toast pid==0).
    tracker.OnMessage(Messenger::WeChat, 100);
    tracker.OnMessage(Messenger::QQ, 0);
    tracker.OnMessage(Messenger::QQ, 200);
    tracker.OnMessage(Messenger::Feishu, 300);
    tracker.OnMessage(Messenger::WeCom, 400);
    tracker.OnMessage(Messenger::DingTalk, 500);
    EXPECT_EQ(tracker.Count(Messenger::QQ), 2) << "QQ combines pid and toast badge counts";
    EXPECT_EQ(tracker.Count(Messenger::Feishu), 1) << "Feishu tracks unread count";

    // Opening QQ's main window clears QQ (both its pid and toast entries) while leaving others intact.
    EXPECT_TRUE(tracker.ClearOnForeground(Messenger::QQ, 200)) << "foreground QQ main window clears badge";
    EXPECT_EQ(tracker.Count(Messenger::QQ), 0) << "QQ badge is 0 after opening main window once";
    EXPECT_FALSE(tracker.ClearOnForeground(Messenger::QQ, 200)) << "repeat foreground clear reports no change";
    EXPECT_EQ(tracker.Count(Messenger::WeChat), 1) << "other messengers keep their badges";
    EXPECT_EQ(tracker.Count(Messenger::Feishu), 1) << "other messengers keep their badges";
    EXPECT_EQ(tracker.Count(Messenger::WeCom), 1) << "other messengers keep their badges";
    EXPECT_EQ(tracker.Count(Messenger::DingTalk), 1) << "other messengers keep their badges";

    // A second QQ instance (different PID) is unaffected when pid 200 comes to the foreground.
    tracker.OnMessage(Messenger::QQ, 201);
    EXPECT_TRUE(tracker.ClearOnForeground(Messenger::QQ, 200) == false && tracker.Count(Messenger::QQ) == 1) << "separate instance keeps its own badge";

    // Opening each remaining messenger clears it; new arrivals afterwards increment again from 0.
    for (Messenger m : {Messenger::WeChat, Messenger::Feishu, Messenger::WeCom, Messenger::DingTalk}) {
        EXPECT_TRUE(tracker.ClearOnForeground(m, 0)) << "foreground main window clears messenger badge";
        EXPECT_EQ(tracker.Count(m), 0) << "cleared messenger badge is 0";
        tracker.OnMessage(m, 999);
        EXPECT_EQ(tracker.Count(m), 1) << "new arrival after leaving foreground increments again";
    }
    // Multi-process helper-PID badge fallback: pid 0 / helper PID vs specific instance count query.
    tracker.OnMessage(Messenger::Feishu, 0);
    tracker.OnMessage(Messenger::Feishu, 301);
    EXPECT_EQ(tracker.Count(Messenger::Feishu, 301), 2) << "per-pid query includes pid 0 toast notifications";
    EXPECT_EQ(tracker.Count(Messenger::Feishu, 302), 1) << "unrelated pid query still includes pid 0 toast notifications";
    EXPECT_TRUE(tracker.ClearOnForeground(Messenger::Feishu, 0)) << "clearing with pid 0 removes helper-pid and toast counts together";
    EXPECT_EQ(tracker.Count(Messenger::Feishu), 0) << "Feishu badge is 0 after clearing pid 0";

    // ExactCount and Pids avoid double-counting pid 0 across multi-instance PID queries.
    MessengerBadgeTracker isolatedTracker;
    isolatedTracker.OnMessage(Messenger::WeChat, 0);
    isolatedTracker.OnMessage(Messenger::WeChat, 100);
    isolatedTracker.OnMessage(Messenger::WeChat, 200);
    isolatedTracker.OnMessage(Messenger::WeChat, 200);
    EXPECT_EQ(isolatedTracker.ExactCount(Messenger::WeChat, 0), 1);
    EXPECT_EQ(isolatedTracker.ExactCount(Messenger::WeChat, 100), 1);
    EXPECT_EQ(isolatedTracker.ExactCount(Messenger::WeChat, 200), 2);
    const std::vector<DWORD> pids = isolatedTracker.Pids(Messenger::WeChat);
    EXPECT_EQ(pids, (std::vector<DWORD>{100, 200}));
}

TEST(MessengersTest, PerPidBadgeIsolationForMultiInstance)
{
    MessengerBadgeTracker tracker;
    tracker.OnMessage(Messenger::QQ, 101);
    tracker.OnMessage(Messenger::QQ, 101);
    tracker.OnMessage(Messenger::QQ, 202);

    EXPECT_EQ(tracker.ExactCount(Messenger::QQ, 101), 2);
    EXPECT_EQ(tracker.ExactCount(Messenger::QQ, 202), 1);
    EXPECT_EQ(tracker.ExactCount(Messenger::QQ, 0), 0);
    EXPECT_EQ(tracker.Count(Messenger::QQ), 3);

    // Foregrounding PID 101 clears only PID 101's badge; PID 202 keeps its badge.
    tracker.ClearOnForeground(Messenger::QQ, 101);
    EXPECT_EQ(tracker.ExactCount(Messenger::QQ, 101), 0);
    EXPECT_EQ(tracker.ExactCount(Messenger::QQ, 202), 1);
    EXPECT_EQ(tracker.Count(Messenger::QQ), 1);
}

TEST(MessengersTest, MultiInstanceKeysAndDetection)
{
    EXPECT_TRUE(IsMultiInstanceMessenger(L"D:\\Apps\\Weixin\\Weixin.exe"));
    EXPECT_TRUE(IsMultiInstanceMessenger(L"C:\\Program Files\\Tencent\\WeChat\\WeChat.exe"));
    EXPECT_TRUE(IsMultiInstanceMessenger(L"C:\\Program Files\\Tencent\\QQNT\\QQ.exe"));
    EXPECT_TRUE(IsMultiInstanceMessenger(L"C:\\Program Files (x86)\\Tencent\\TIM\\Bin\\TIM.exe"));
    EXPECT_TRUE(IsMultiInstanceMessenger(L"d:\\apps\\weixin\\weixin.exe#pid:4242"));
    EXPECT_TRUE(IsMultiInstanceMessenger(L"tencent.qq_8wekyb3d8bbwe!app"));
    EXPECT_TRUE(IsMultiInstanceMessenger(L"wechat"));
    EXPECT_FALSE(IsMultiInstanceMessenger(L"C:\\Apps\\Feishu\\Feishu.exe"));
    EXPECT_FALSE(IsMultiInstanceMessenger(L"C:\\Apps\\WXWork\\WXWork.exe"));
    EXPECT_FALSE(IsMultiInstanceMessenger(L"C:\\Apps\\QQMusic\\QQMusic.exe"));
    EXPECT_FALSE(IsMultiInstanceMessenger(L"QQMusic"));
    EXPECT_FALSE(IsMultiInstanceMessenger(L""));

    EXPECT_EQ(InstanceTaskKey(L"d:\\apps\\weixin\\weixin.exe", 1001), L"d:\\apps\\weixin\\weixin.exe#pid:1001");
    EXPECT_EQ(InstanceTaskKey(L"d:\\apps\\weixin\\weixin.exe#pid:999", 1001), L"d:\\apps\\weixin\\weixin.exe#pid:1001");
    EXPECT_EQ(InstanceTaskKey(L"d:\\apps\\weixin\\weixin.exe", 0), L"d:\\apps\\weixin\\weixin.exe");
    EXPECT_EQ(InstanceTaskKey(L"c:\\windows\\notepad.exe", 1001), L"c:\\windows\\notepad.exe");

    EXPECT_EQ(BaseTaskKey(L"d:\\apps\\weixin\\weixin.exe#pid:1001"), L"d:\\apps\\weixin\\weixin.exe");
    EXPECT_EQ(BaseTaskKey(L"d:\\apps\\weixin\\weixin.exe#1"), L"d:\\apps\\weixin\\weixin.exe#1");
    EXPECT_EQ(BaseTaskKey(L"d:\\apps\\weixin\\weixin.exe#pid:abc"), L"d:\\apps\\weixin\\weixin.exe#pid:abc");

    EXPECT_EQ(TaskKeyPid(L"d:\\apps\\weixin\\weixin.exe#pid:1001"), 1001u);
    EXPECT_EQ(TaskKeyPid(L"d:\\apps\\weixin\\weixin.exe"), 0u);
    EXPECT_EQ(TaskKeyPid(L"d:\\apps\\weixin\\weixin.exe#pid:0"), 0u);
    EXPECT_EQ(TaskKeyPid(L"d:\\apps\\weixin\\weixin.exe#pid:4294967296"), 0u);
}

TEST(MessengersTest, ChatGptAndAntigravityBadges)
{
    // Non-chat desktop apps must never enter Messenger (which gates launch fallback & synthetic cards).
    EXPECT_EQ(MessengerOfProgram(L"C:\\Program Files\\WindowsApps\\OpenAI.Codex_26.1201.5006.0_x64__2p2nqsd0c76g0\\app\\ChatGPT.exe"), Messenger::None);
    EXPECT_EQ(MessengerOfProgram(L"C:\\Users\\demo\\AppData\\Local\\Programs\\antigravity\\Antigravity.exe"), Messenger::None);

    // Program & AUMID matching for ChatGPT/Codex and Antigravity.
    EXPECT_EQ(BadgeAppOfProgram(L"C:\\Program Files\\WindowsApps\\OpenAI.Codex_26.1201.5006.0_x64__2p2nqsd0c76g0\\app\\ChatGPT.exe"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfProgram(L"Codex.exe"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfProgram(L"C:\\Users\\demo\\AppData\\Local\\Programs\\antigravity\\Antigravity.exe"), BadgeApp::Antigravity);
    EXPECT_EQ(BadgeAppOfProgram(L"C:\\Users\\demo\\AppData\\Local\\AnthropicClaude\\app-0.9.0\\claude.exe"), BadgeApp::Claude);
    EXPECT_EQ(BadgeAppOfProgram(L"chrome.exe"), BadgeApp::None);
    EXPECT_EQ(BadgeAppOfProgram(L"Weixin.exe"), BadgeApp::None);

    EXPECT_EQ(BadgeAppOfAumid(L"OpenAI.Codex_2p2nqsd0c76g0!App"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfAumid(L"OpenAI.ChatGPT-Desktop_8wekyb3d8bbwe!App"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfAumid(L"com.openai.codex"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfAumid(L"electron.app.Antigravity"), BadgeApp::Antigravity);
    EXPECT_EQ(BadgeAppOfAumid(L"Google.AntigravityIDE"), BadgeApp::Antigravity);
    EXPECT_EQ(BadgeAppOfAumid(L"Claude_pzs8sxrjxfjjc!Claude"), BadgeApp::Claude);
    EXPECT_EQ(BadgeAppOfAumid(L"com.squirrel.claude.claude"), BadgeApp::Claude);
    EXPECT_EQ(BadgeAppOfAumid(L"Anthropic.Claude"), BadgeApp::Claude);

    EXPECT_EQ(BadgeAppOfNotice(L"windows", L"ChatGPT", L"OpenAI.Codex_2p2nqsd0c76g0!App"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfNotice(L"windows", L"Antigravity", L"electron.app.Antigravity"), BadgeApp::Antigravity);
    EXPECT_EQ(BadgeAppOfNotice(L"windows", L"Antigravity IDE", L""), BadgeApp::Antigravity);
    EXPECT_EQ(BadgeAppOfNotice(L"windows", L"Claude", L"Claude_pzs8sxrjxfjjc!Claude"), BadgeApp::Claude);
    EXPECT_EQ(BadgeAppOfNotice(L"windows", L"Claude", L""), BadgeApp::Claude);
    EXPECT_EQ(BadgeAppOfNotice(L"wechat", L"ChatGPT", L""), BadgeApp::None);

    EXPECT_EQ(BadgeAppOfKeyOrPin(L"openai.codex_2p2nqsd0c76g0!app#pid:1234", L"", L"OpenAI.Codex_2p2nqsd0c76g0!App"), BadgeApp::ChatGPT);
    EXPECT_EQ(BadgeAppOfKeyOrPin(L"c:\\users\\demo\\appdata\\local\\programs\\antigravity\\antigravity.exe", L"", L""), BadgeApp::Antigravity);
    EXPECT_EQ(BadgeAppOfKeyOrPin(L"c:\\users\\demo\\appdata\\local\\anthropicclaude\\claude.exe", L"", L""), BadgeApp::Claude);

    // AppBadgeTracker counting, toast/flash deduplication, foreground clear, and cap.
    AppBadgeTracker tracker;
    EXPECT_FALSE(tracker.Any());

    // Toast first, followed by accompanying flash within 5s -> count stays 1.
    EXPECT_TRUE(tracker.OnNotice(BadgeApp::ChatGPT, 1000));
    EXPECT_FALSE(tracker.OnFlash(BadgeApp::ChatGPT, 1800));
    EXPECT_EQ(tracker.Count(BadgeApp::ChatGPT), 1);

    // Flash first (without prior toast), followed by matching toast within 3s -> count goes +1 total.
    EXPECT_TRUE(tracker.OnFlash(BadgeApp::Antigravity, 10000));
    EXPECT_EQ(tracker.Count(BadgeApp::Antigravity), 1);
    EXPECT_FALSE(tracker.OnNotice(BadgeApp::Antigravity, 10500));
    EXPECT_EQ(tracker.Count(BadgeApp::Antigravity), 1);

    // Repeated flash within quiet window ignored (extends burst); subsequent flash after 8s increments.
    EXPECT_FALSE(tracker.OnFlash(BadgeApp::Antigravity, 12000));
    EXPECT_FALSE(tracker.OnFlash(BadgeApp::Antigravity, 19999));
    EXPECT_EQ(tracker.Count(BadgeApp::Antigravity), 1);
    EXPECT_TRUE(tracker.OnFlash(BadgeApp::Antigravity, 28000));
    EXPECT_EQ(tracker.Count(BadgeApp::Antigravity), 2);

    // Bringing Antigravity to foreground clears only Antigravity.
    EXPECT_TRUE(tracker.ClearOnForeground(BadgeApp::Antigravity));
    EXPECT_EQ(tracker.Count(BadgeApp::Antigravity), 0);
    EXPECT_FALSE(tracker.ClearOnForeground(BadgeApp::Antigravity));
    EXPECT_EQ(tracker.Count(BadgeApp::ChatGPT), 1);

    // Subsequent toast after clearing increments cleanly and caps at 999.
    EXPECT_TRUE(tracker.OnNotice(BadgeApp::Antigravity, 29000));
    EXPECT_EQ(tracker.Count(BadgeApp::Antigravity), 1);
    for (int i = 0; i < 1050; ++i)
        tracker.OnNotice(BadgeApp::ChatGPT, 30000ull + ULONGLONG(i) * 100);
    EXPECT_EQ(tracker.Count(BadgeApp::ChatGPT), 999);

    tracker.ClearAll();
    EXPECT_FALSE(tracker.Any());
}

} // namespace
