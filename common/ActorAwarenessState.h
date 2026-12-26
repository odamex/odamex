// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 2026 by Jim Thoenen.
//
// This program is free software; you can redistribute it and/or
// modify it under the terms of the GNU General Public License
// as published by the Free Software Foundation; either version 2
// of the License, or (at your option) any later version.
//
// This program is distributed in the hope that it will be useful,
// but WITHOUT ANY WARRANTY; without even the implied warranty of
// MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
// GNU General Public License for more details.
//
// DESCRIPTION:
//  Utility to capture a mobj's corresponding level of awareness for each player.
//
//-----------------------------------------------------------------------------

#pragma once

#include <algorithm>
#include <array>
#include <atomic>
#include <cstddef>
#include <cstdint>
#include <limits>
#include <vector>

enum class AwarenessEnum : uint8_t
{
	NOT_AWARE = 0,
	ALWAYS_AWARE,       ///< Permanently fully aware.  Avatars and all players.  Key part of nth_element comparator.
	FULLY_AWARE,        ///< All messages active, full fidelity.
	SEMI_AWARE,         ///< Reduced reliable traffic.
	BARELY_AWARE        ///< On life support.
};

/// Holds every player's awareness of every mobj, one byte each, outside of the mobjs themselves.
///
/// There is one array per player id, indexed by a slot number that each mobj owns for its whole lifetime.
/// Slots are recycled, so the arrays stay about as long as the most mobjs that ever
/// existed at once, unlike netids which only ever go up.
///
/// Threading: the server writes to its players from worker threads, one player per worker.
/// 
/// Get() and Set() are thread safe as long as each worker sticks to its own player's id.
/// 
/// Everything else must be called only when no workers are running.
class ActorAwarenessStore
{
	public:

		/// Every mobj calls this once when it's constructed.
		/// Nobody is aware of this new slot yet.
		[[nodiscard]]
		static uint32_t AcquireSlot()
		{
			if (s_freeSlots.empty())
			{
				return s_slotCount++;
			}

			const uint32_t slot = s_freeSlots.back();
			s_freeSlots.pop_back();
			return slot;
		}

		/// Every mobj calls this once when it's destructed.
		static void ReleaseSlot(uint32_t slot)
		{
			const std::size_t playerCount = s_playerCount.load(std::memory_order_relaxed);
			for (std::size_t playerId = 0; playerId < playerCount; ++playerId)
			{
				Set(playerId, slot, AwarenessEnum::NOT_AWARE);
			}
			s_freeSlots.push_back(slot);
		}

		[[nodiscard]]
		static AwarenessEnum Get(std::size_t playerId, uint32_t slot)
		{
			const auto& slots = s_players[playerId];
			return slot < slots.size() ? slots[slot] : AwarenessEnum::NOT_AWARE;
		}

		static void Set(std::size_t playerId, uint32_t slot, AwarenessEnum awareness)
		{
			auto& slots = s_players[playerId];
			if (slot >= slots.size())
			{
				if (awareness == AwarenessEnum::NOT_AWARE)
				{
					return;
				}

				slots.resize(s_slotCount, AwarenessEnum::NOT_AWARE);

				std::size_t playerCount = s_playerCount.load(std::memory_order_relaxed);
				while (playerCount <= playerId and
				       not s_playerCount.compare_exchange_weak(playerCount, playerId + 1, std::memory_order_relaxed))
				{
				}
			}
			slots[slot] = awareness;
		}

		/// Forget everything about a player, so that whoever gets their id next starts fresh.
		static void ClearPlayer(std::size_t playerId)
		{
			std::ranges::fill(s_players[playerId], AwarenessEnum::NOT_AWARE);
		}

	private:

		/// Player ids are bytes.
		static constexpr std::size_t MAX_PLAYER_IDS = std::numeric_limits<uint8_t>::max() + 1;

		static inline std::array<std::vector<AwarenessEnum>, MAX_PLAYER_IDS> s_players;
		static inline std::atomic<std::size_t> s_playerCount { 0 };  ///< One past the highest id with an array.

		static inline std::vector<uint32_t> s_freeSlots;
		static inline uint32_t              s_slotCount { 0 };
};
