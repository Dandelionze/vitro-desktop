#include "feedback_reminder.h"
#include "notice_actions.h"

#include <gtest/gtest.h>

namespace {
using namespace vitro;

TEST(FeedbackReminderTest, ActiveMinutesAndDeferral)
{
    FeedbackReminder reminder{1000, 58};
    EXPECT_FALSE(reminder.SampleDue(60999));
    EXPECT_TRUE(reminder.SampleDue(61000));
    EXPECT_FALSE(reminder.Advance(false, false));
    EXPECT_EQ(reminder.minutes, 58u);
    EXPECT_TRUE(reminder.SampleDue(900000));
    EXPECT_FALSE(reminder.Advance(false, true));
    EXPECT_TRUE(reminder.Advance(false, true));
    EXPECT_FALSE(reminder.Advance(false, false));
    EXPECT_TRUE(reminder.Advance(false, true));
    EXPECT_EQ(reminder.minutes, 60u);
    reminder.finished = true;
    EXPECT_FALSE(reminder.SampleDue(1000000));
}

TEST(FeedbackReminderTest, FirstVisitStopsRemindersEvenWithoutSubmission)
{
    FeedbackReminder reminder{0, 59};
    EXPECT_FALSE(reminder.Advance(true, true));
    EXPECT_FALSE(reminder.SampleDue(60000));
    EXPECT_FALSE(reminder.Advance(false, true));
}

TEST(FeedbackReminderTest, ClickOpensFeedback)
{
    static std::wstring page;
    NoticeActionEnv env;
    env.openSettings = [](const wchar_t* id) { page = id; };
    Notice notice;
    notice.action = L"settings:feedback";
    EXPECT_TRUE(RunNoticeAction(env, notice));
    EXPECT_EQ(page, L"feedback");
}

} // namespace
