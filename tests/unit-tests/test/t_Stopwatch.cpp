#include "gtest/gtest.h"

#include <array>
#include <filesystem>
#include <fstream>
#include <memory>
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

TEST(StopwatchSelfTimes, ExcludeCallsAndHandleRecursion)
{
    const std::array functions = {std::make_shared<Stopwatch>("a"), std::make_shared<Stopwatch>("b")};
    StopwatchSelfTimes self_times(functions);
    self_times.Enable();

    // a calls b, which calls a again.
    std::array clocks = {StopwatchClock(100), StopwatchClock(110), StopwatchClock(130),
                         StopwatchClock(170), StopwatchClock(250), StopwatchClock(410)};
    std::array<StopwatchSelfScope, 3> scopes;
    scopes[0].start(self_times, 0, clocks[0]);
    scopes[1].start(self_times, 1, clocks[1]);
    scopes[2].start(self_times, 0, clocks[2]);
    scopes[2].stop(clocks[3]);
    scopes[1].stop(clocks[4]);
    scopes[0].stop(clocks[5]);
    self_times.Sample();

    EXPECT_EQ(self_times.Find(*functions[0])->Duration(), 10u + 40u + 160u);
    EXPECT_EQ(self_times.Find(*functions[1])->Duration(), 20u + 80u);
    EXPECT_EQ(self_times.Find(Stopwatch("c")), nullptr);
}

TEST(StopwatchSelfTimes, DisablingMidwayIsSafe)
{
    const std::array functions = {std::make_shared<Stopwatch>("a"), std::make_shared<Stopwatch>("b")};
    StopwatchSelfTimes self_times(functions);
    self_times.Enable();
    {
        std::array clocks = {StopwatchClock(100), StopwatchClock(110)};
        std::array<StopwatchSelfScope, 2> scopes;
        scopes[0].start(self_times, 0, clocks[0]);
        scopes[1].start(self_times, 1, clocks[1]);
        self_times.Disable();
    }
    self_times.Enable();
    std::array clocks = {StopwatchClock(200), StopwatchClock(230)};
    StopwatchSelfScope scope;
    scope.start(self_times, 1, clocks[0]);
    scope.stop(clocks[1]);
    self_times.Sample();
    EXPECT_EQ(self_times.Find(*functions[0])->Duration(), 0u);
    EXPECT_EQ(self_times.Find(*functions[1])->Duration(), 30u);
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
