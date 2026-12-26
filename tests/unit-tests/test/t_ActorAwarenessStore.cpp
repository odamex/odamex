#include "gtest/gtest.h"

#include "ActorAwarenessState.h"

using enum AwarenessEnum;

TEST(ActorAwarenessStore, NewSlotIsUnknownToEveryone)
{
    const uint32_t slot = ActorAwarenessStore::AcquireSlot();

    for (size_t playerId = 0; playerId < 256; ++playerId)
    {
        EXPECT_EQ(ActorAwarenessStore::Get(playerId, slot), NOT_AWARE);
    }
    ActorAwarenessStore::ReleaseSlot(slot);
}

TEST(ActorAwarenessStore, PlayersAndSlotsAreIndependent)
{
    const uint32_t first  = ActorAwarenessStore::AcquireSlot();
    const uint32_t second = ActorAwarenessStore::AcquireSlot();
    ASSERT_NE(first, second);

    ActorAwarenessStore::Set(1,   first,  FULLY_AWARE);
    ActorAwarenessStore::Set(255, second, SEMI_AWARE);

    EXPECT_EQ(ActorAwarenessStore::Get(1,   first),  FULLY_AWARE);
    EXPECT_EQ(ActorAwarenessStore::Get(1,   second), NOT_AWARE);
    EXPECT_EQ(ActorAwarenessStore::Get(255, first),  NOT_AWARE);
    EXPECT_EQ(ActorAwarenessStore::Get(255, second), SEMI_AWARE);

    ActorAwarenessStore::ReleaseSlot(first);
    ActorAwarenessStore::ReleaseSlot(second);
}

// A new mobj must never look like the dead one whose slot it took over.
TEST(ActorAwarenessStore, RecycledSlotStartsClean)
{
    const uint32_t slot = ActorAwarenessStore::AcquireSlot();
    ActorAwarenessStore::Set(1,   slot, ALWAYS_AWARE);
    ActorAwarenessStore::Set(255, slot, BARELY_AWARE);
    ActorAwarenessStore::ReleaseSlot(slot);

    const uint32_t recycled = ActorAwarenessStore::AcquireSlot();
    ASSERT_EQ(recycled, slot);
    EXPECT_EQ(ActorAwarenessStore::Get(1,   recycled), NOT_AWARE);
    EXPECT_EQ(ActorAwarenessStore::Get(255, recycled), NOT_AWARE);
    ActorAwarenessStore::ReleaseSlot(recycled);
}

// Player ids get reused too.
TEST(ActorAwarenessStore, ClearPlayerOnlyAffectsThatPlayer)
{
    const uint32_t slot = ActorAwarenessStore::AcquireSlot();
    ActorAwarenessStore::Set(1, slot, FULLY_AWARE);
    ActorAwarenessStore::Set(2, slot, FULLY_AWARE);

    ActorAwarenessStore::ClearPlayer(1);

    EXPECT_EQ(ActorAwarenessStore::Get(1, slot), NOT_AWARE);
    EXPECT_EQ(ActorAwarenessStore::Get(2, slot), FULLY_AWARE);
    ActorAwarenessStore::ReleaseSlot(slot);
}
