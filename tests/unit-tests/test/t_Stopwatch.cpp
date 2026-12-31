#include "gtest/gtest.h"

#include <filesystem>
#include <fstream>
#include <string>

#include "Stopwatch.h"
#include "StopwatchManager.h"

TEST(Stopwatch, DisabledMeasuresNothing)
{
    Stopwatch watch("test");
    watch.Restart(100);
    watch.Stop(150);
    EXPECT_EQ(watch.Sample(), 0u);
}

TEST(Stopwatch, RestartAccumulates)
{
    Stopwatch watch("test");
    watch.Enable();
    watch.Restart(100);
    watch.Stop(150);
    watch.Restart(200);
    watch.Stop(225);
    EXPECT_EQ(watch.Duration(), 0u);    // Not sampled yet
    EXPECT_EQ(watch.Sample(), 75u);
    EXPECT_EQ(watch.Duration(), 75u);
}

TEST(Stopwatch, SampleBeginsNewInterval)
{
    Stopwatch watch("test");
    watch.Enable();
    watch.Restart(100);
    watch.Stop(150);
    watch.Sample();
    watch.Restart(200);
    watch.Stop(210);
    EXPECT_EQ(watch.Sample(), 10u);
    EXPECT_EQ(watch.Sample(), 0u);      // Didn't run since
}

TEST(Stopwatch, StartDiscardsPreviousInterval)
{
    Stopwatch watch("test");
    watch.Enable();
    watch.Restart(0);
    watch.Stop(1'000'000'000'000);
    watch.Start();
    watch.Stop();
    EXPECT_LT(watch.Sample(), 1'000'000'000'000u);
}

TEST(Stopwatch, DisableAbandonsInterval)
{
    Stopwatch watch("test");
    watch.Enable();
    watch.Restart(100);
    watch.Stop(150);
    watch.Sample();
    watch.Restart(200);
    watch.Disable();
    EXPECT_EQ(watch.Duration(), 0u);
    watch.Enable();
    watch.Stop(1000);
    EXPECT_EQ(watch.Sample(), 0u);
}

TEST(Stopwatch, RemembersFirstStart)
{
    Stopwatch watch("test");
    watch.Enable();
    Stopwatch::SetCurrentSection(3);
    watch.Restart(100);
    watch.Stop(150);
    Stopwatch::SetCurrentSection(4);
    watch.Restart(200);
    watch.Stop(210);
    watch.Sample();
    EXPECT_EQ(watch.FirstStartTime(), 100u);
    EXPECT_EQ(watch.Section(), 3);
    watch.Sample();
    EXPECT_EQ(watch.FirstStartTime(), 0u);
    Stopwatch::SetCurrentSection(0);
}

TEST(StopwatchScope, RunsUntilTheOutermostScopeEnds)
{
    Stopwatch watch("test");
    watch.Enable();
    {
        const StopwatchScope outer(watch);
        {
            const StopwatchScope inner(watch);
        }
        EXPECT_TRUE(watch.IsRunning());
    }
    EXPECT_FALSE(watch.IsRunning());
}

TEST(StopwatchScope, StopsEarly)
{
    Stopwatch watch("test");
    watch.Enable();
    StopwatchScope scope(watch);
    scope.stop();
    EXPECT_FALSE(watch.IsRunning());

    // Must not stop it for whoever started it since.
    watch.Restart();
    scope.stop();
    EXPECT_TRUE(watch.IsRunning());
}

TEST(StopwatchScope, IgnoresDisabled)
{
    Stopwatch watch("test");
    const StopwatchScope disabled(watch);
    EXPECT_FALSE(watch.IsRunning());
}

TEST(StopwatchManager, FailedRecordingLeavesNoColumns)
{
    const auto dir  = std::filesystem::path(testing::TempDir());
    const auto good = dir / "odagtest_stopwatch.csv";
    const auto bad  = dir / "odagtest_no_such_directory" / "stopwatch.csv";

    StopwatchManager manager;
    manager.CreateStopwatch("test")->Enable();

    EXPECT_FALSE(manager.StartRecording(bad.string()));
    ASSERT_TRUE(manager.StartRecording(good.string()));
    EXPECT_TRUE(manager.StopRecording());

    std::string heading;
    {
        std::ifstream file(good);
        std::getline(file, heading);
    }
    std::filesystem::remove(good);

    EXPECT_EQ(heading, "sample,gametic,test");
}
