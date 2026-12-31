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
