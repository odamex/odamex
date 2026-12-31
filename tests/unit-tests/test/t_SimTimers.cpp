#include "gtest/gtest.h"

#include <algorithm>
#include <memory>
#include <vector>

#include "m_instrumentation.h"
#include "p_instrumentation.h"

class SimTimers : public testing::Test
{
protected:
    Stopwatch& watch = *g_SimStopwatches[static_cast<size_t>(SimTimer::CHECK_SIGHT)];

    void SetUp() override { watch.Enable(); }
    void TearDown() override { watch.Disable(); }
};

TEST_F(SimTimers, OnlyRunDuringTics)
{
    {
        const SimTimerScope timer(SimTimer::CHECK_SIGHT);
        EXPECT_FALSE(watch.IsRunning());
    }

    const SimTicScope tic;
    {
        const SimTimerScope timer(SimTimer::CHECK_SIGHT);
        EXPECT_TRUE(watch.IsRunning());
    }
    EXPECT_FALSE(watch.IsRunning());
}

TEST_F(SimTimers, RecursionDoesNotStopEarly)
{
    const SimTicScope tic;
    SimTimerScope outer(SimTimer::CHECK_SIGHT);
    {
        const SimTimerScope inner(SimTimer::CHECK_SIGHT);
    }
    EXPECT_TRUE(watch.IsRunning());
    outer.stop();
    EXPECT_FALSE(watch.IsRunning());
}

TEST_F(SimTimers, DisabledDoesNotRun)
{
    watch.Disable();
    const SimTicScope tic;
    const SimTimerScope timer(SimTimer::CHECK_SIGHT);
    EXPECT_FALSE(watch.IsRunning());
}

TEST_F(SimTimers, AllHaveAStopwatch)
{
    for (const auto& stopwatch : g_SimStopwatches)
        EXPECT_NE(stopwatch, nullptr);
}

TEST(SimCategories, AddUpToTheTic)
{
    std::vector<std::shared_ptr<Stopwatch>> categories;
    for (const auto& [name, watch] : SimInstr().Find(SIM_PRESET_REGEX))
        categories.push_back(watch);
    ASSERT_EQ(categories.size(), NUM_SIM_CATEGORIES);

    const auto count_running = [&] {
        return std::ranges::count_if(categories, [](const auto& w) { return w->IsRunning(); });
    };
    const auto is_running = [&](SimCategory category) {
        return std::ranges::any_of(categories, [&](const auto& w) {
            return w->IsRunning() and P_GetSimCategoryIndex(*w) == static_cast<int>(category);
        });
    };

    for (const auto& watch : categories)
        watch->Enable();
    {
        const SimTicScope tic;
        EXPECT_TRUE(is_running(SimCategory::OTHER));
        {
            const SimTimerScope move(SimTimer::TRY_MOVE);
            EXPECT_TRUE(is_running(SimCategory::MOVEMENT));
            SimTimerScope things(SimTimer::BLOCK_THINGS);
            EXPECT_TRUE(is_running(SimCategory::BLOCKMAP));
            {
                const SimTimerScope nested(SimTimer::TRY_MOVE);
                EXPECT_TRUE(is_running(SimCategory::MOVEMENT));
                EXPECT_EQ(count_running(), 1);
            }
            EXPECT_TRUE(is_running(SimCategory::BLOCKMAP));
            things.stop();
            EXPECT_TRUE(is_running(SimCategory::MOVEMENT));
        }
        EXPECT_TRUE(is_running(SimCategory::OTHER));
        EXPECT_EQ(count_running(), 1);
    }
    EXPECT_EQ(count_running(), 0);
    for (const auto& watch : categories)
        watch->Disable();
}

TEST(SimCategories, GroupsHoldTheirFunctions)
{
    const auto groups = P_GetSimStopwatchGroups();
    size_t count = 0;
    for (const auto& group : groups)
    {
        EXPECT_FALSE(group.stopwatches.empty()) << group.name;
        count += group.stopwatches.size();
    }

    size_t expected = 0;
    for (size_t i = 0; i < g_SimStopwatches.size(); i++)
        expected += P_GetSimCategory(static_cast<SimTimer>(i)) != SimCategory::COUNT ? 1 : 0;
    EXPECT_EQ(count, expected);

    const StopwatchGroup* sight = FindStopwatchGroup(groups, "Tic_Sight");
    ASSERT_NE(sight, nullptr);
    ASSERT_EQ(sight->stopwatches.size(), 1u);
    EXPECT_EQ(sight->stopwatches[0]->GetName(), "P_CheckSight");
}

TEST(SimCategories, FoundWithoutPrefixOrCase)
{
    const auto groups = P_GetSimStopwatchGroups();
    const StopwatchGroup* sight = FindStopwatchGroup(groups, "Tic_Sight");
    ASSERT_NE(sight, nullptr);
    EXPECT_EQ(FindStopwatchGroup(groups, "sight"), sight);
    EXPECT_EQ(FindStopwatchGroup(groups, "TIC_SIGHT"), sight);
    EXPECT_EQ(FindStopwatchGroup(groups, "sigh"), nullptr);
    EXPECT_EQ(FindStopwatchGroup(groups, ""), nullptr);
}

TEST(SimCategories, SelfTimesAddUpToTheCategory)
{
    const auto groups = P_GetSimStopwatchGroups();
    for (const auto& group : groups)
        group.category->Enable();
    g_SimSelfTimes.Enable();
    {
        const SimTicScope tic;
        const SimTimerScope ticker(SimTimer::TICKER); // Not part of any category
        for (int i = 0; i < 1000; i++)
        {
            const SimTimerScope thinker(SimTimer::MOBJ_THINKER);
            const SimTimerScope state(SimTimer::SET_STATE);
            const SimTimerScope chase(SimTimer::CHASE);
            {
                const SimTimerScope move(SimTimer::TRY_MOVE);
                const SimTimerScope things(SimTimer::BLOCK_THINGS);
                const SimTimerScope nested(SimTimer::SET_STATE);
            }
            const SimTimerScope sight(SimTimer::CHECK_SIGHT);
        }
    }
    g_SimSelfTimes.Sample();

    for (const auto& group : groups)
    {
        uint64_t total = 0;
        for (const auto& stopwatch : group.stopwatches)
            total += g_SimSelfTimes.Find(*stopwatch)->Duration();
        EXPECT_EQ(total, group.category->Sample()) << group.name;
        group.category->Disable();
    }
    g_SimSelfTimes.Disable();
}
