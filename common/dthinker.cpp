// Emacs style mode select   -*- C++ -*-
//-----------------------------------------------------------------------------
//
// Copyright (C) 1998-2006 by Randy Heit (ZDoom).
// Copyright (C) 2006-2026 by The Odamex Team.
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
//	MapObj data. Map Objects or mobjs are actors, entities,
//	thinker, take-your-pick... anything that moves, acts, or
//	suffers state changes of more or less violent nature.
//
//-----------------------------------------------------------------------------


#include "odamex.h"


#include "dthinker.h"
#include "z_zone.h"
#include "stats.h"
#include "p_local.h"
#include "p_instrumentation.h"
#include "g_musinfo.h"

IMPLEMENT_SERIAL (DThinker, DObject)

DThinker *DThinker::FirstThinker = NULL;
DThinker *DThinker::LastThinker = NULL;

std::vector<DThinker *> DThinker::s_thinkers;
std::vector<DThinker *> LingerDestroy;

void DThinker::Serialize (FArchive &arc)
{
	Super::Serialize (arc);

	// We do not serialize m_Next or m_Prev, because the DThinker
	// constructor handles them for us.
}

void DThinker::SerializeAll (FArchive &arc, bool hubLoad)
{
	DThinker *thinker;
	if (arc.IsStoring ())
	{
		thinker = FirstThinker;
		while (thinker)
		{
			if (P_ThinkerIsFreecamType(thinker))
			{
				thinker = thinker->m_Next;
				continue;
			}

			if (!(arc.IsReset() && P_ThinkerIsPlayerType(thinker)))
			{
				arc << 1_u8;
				arc << thinker;
			}
			thinker = thinker->m_Next;
		}
		arc << 0_u8;
	}
	else
	{
		if (hubLoad)
			DestroyMostThinkers ();
		else
			DestroyAllThinkers ();

		byte more;
		arc >> more;
		while (more)
		{
			DThinker *thinker;
			arc >> thinker;
			arc >> more;
		}

		P_ResolveMobjToMobjPointers();

		// killough 3/26/98: Spawn icon landings:
		P_SpawnBrainTargets ();
	}
}

DThinker::DThinker() : m_Next(nullptr), m_Prev(LastThinker)
{
	// Add a new thinker at the end of the list.
	if (LastThinker)
		LastThinker->m_Next = this;
	if (!FirstThinker)
		FirstThinker = this;
	LastThinker = this;
	refCount = 0;
	destroyed = false;

	s_thinkers.push_back(this);
	m_optionalVectorIndex = s_thinkers.size() - 1;
}

DThinker::~DThinker() = default;

// This method is necessary if you construct the Thinker in an unconventional way,
// like via a copy ctor.  Otherwise, DThinker::Destroy() runs the risk of stomping
// all over the thinker list.
void DThinker::Orphan()
{
	m_optionalVectorIndex.reset();
	m_Next = nullptr;
	m_Prev = nullptr;
	refCount = 0;
}

void DThinker::Unlink()
{
	if (FirstThinker == this)
		FirstThinker = m_Next;
	if (LastThinker == this)
		LastThinker = m_Prev;
	if (m_Next)
		m_Next->m_Prev = m_Prev;
	if (m_Prev)
		m_Prev->m_Next = m_Next;

	// Please note that we do NOT set m_Next or m_Prev to nullptr because in the event that
	// during a single RunThink(), multiple nodes could be Destroyed / Unlinked, we want to
	// be able to advance through those harmlessly in RunThinkers by just following m_Next.
}

bool DThinker::SpliceBefore(DThinker* io_node)
{
	if (io_node and io_node != this and not (this->WasDestroyed() or io_node->WasDestroyed()))
	{
		if (not (this->m_Next == io_node and io_node->m_Prev == this))  // Are we not already linked in where we want to be?
		{
			Unlink();

			if (FirstThinker == io_node)
			{
				FirstThinker = this;
			}
			m_Next = io_node;
			m_Prev = io_node->m_Prev;
			if (m_Prev)
			{
				m_Prev->m_Next = this;
			}
			io_node->m_Prev = this;
		}
		return true;
	}
	return false;
}

bool DThinker::SpliceAfter(DThinker* io_node)
{
	if (io_node and io_node != this and not (this->WasDestroyed() or io_node->WasDestroyed()))
	{
		if (not (this->m_Prev == io_node and io_node->m_Next == this))  // Are we not already linked in where we want to be?
		{
			Unlink();

			if (LastThinker == io_node)
			{
				LastThinker = this;
			}
			m_Next = io_node->m_Next;
			if (m_Next)
			{
				m_Next->m_Prev = this;
			}
			m_Prev = io_node;
			io_node->m_Next = this;
		}
		return true;
	}
	return false;
}

void DThinker::Destroy ()
{
	// denis - allow this function to be safely called multiple times
	if(destroyed)
		return;

	Unlink();

	if (m_optionalVectorIndex.has_value())
	{
		if (s_thinkers.size() > 0)
		{
			s_thinkers.back()->m_optionalVectorIndex = m_optionalVectorIndex;
			std::swap(s_thinkers.back(), s_thinkers[* m_optionalVectorIndex]);
			s_thinkers.pop_back();
		}
		m_optionalVectorIndex.reset();
	}

	destroyed = true;

	if(refCount)
	{
		LingerDestroy.push_back(this); // something is still finding this pointer useful
	}
	else
		Super::Destroy ();

	size_t l = LingerDestroy.size();
	for(size_t i = 0; i < l; i++)
	{
		DThinker *obj = LingerDestroy[i];
		if(!obj->refCount)
		{
			obj->ObjectFlags |= OF_Cleanup;
			LingerDestroy.erase(LingerDestroy.begin() + i);
			l--; i--;
			delete obj;
		}
	}
}

// Destroy every thinker
void DThinker::DestroyAllThinkers ()
{
	DThinker *currentthinker = FirstThinker;
	while (currentthinker)
	{
		DThinker *next = currentthinker->m_Next;
		currentthinker->Destroy ();
		currentthinker = next;
	}
	DObject::EndFrame ();

	for (DThinker *obj : LingerDestroy)
	{
//		if(!obj->refCount)
		{
			obj->ObjectFlags |= OF_Cleanup;
			delete obj;
		}
	}
	LingerDestroy.clear();
}

// Destroy all thinkers except for player-controlled actors
void DThinker::DestroyMostThinkers ()
{
	DThinker *thinker = FirstThinker;
	while (thinker)
	{
		DThinker *next = thinker->m_Next;
		if (!thinker->IsKindOf (RUNTIME_CLASS (AActor)) ||
			static_cast<AActor *>(thinker)->player == NULL ||
			static_cast<AActor *>(thinker)->player->mo
			 != static_cast<AActor *>(thinker))
		{
			thinker->Destroy ();
		}
		thinker = next;
	}
	DObject::EndFrame ();
}

//
// IndependentThinker
//
// Returns true if a DThinker object is ticked independently elsewhere.
// Returns false if it should be ticked in DThinker::RunThinkers
//
bool IndependentThinker(DThinker *thinker)
{
	// Only have independent thinkers in client/server mode
	if (!multiplayer || demoplayback)
		return false;

	if (thinker->IsKindOf (RUNTIME_CLASS (AActor)))
	{
		AActor *mobj = static_cast<AActor*>(thinker);
		if (!mobj->player || mobj->player->spectator)
			return false;

		// Clientside prediction takes care of ticking
		if (clientside)
			return true;

		// Server ticks players as it processes their ticcmds
		if (serverside)
			return true;
	}

	if (thinker->IsA(RUNTIME_CLASS (DPillar)) ||
		thinker->IsA(RUNTIME_CLASS (DElevator)) ||
		thinker->IsA(RUNTIME_CLASS (DFloor)) ||
		thinker->IsA(RUNTIME_CLASS (DCeiling)) ||
		thinker->IsA(RUNTIME_CLASS (DPlat)) ||
		thinker->IsA(RUNTIME_CLASS (DDoor)))
	{
		// Client ticks movable sectors in prediction code
		if (clientside)
			return true;
	}

	return false;
}


void DThinker::RunThinkers ()
{
	const SimTimerScope timer(SimTimer::RUN_THINKERS);

	DThinker* currentthinker;

	BEGIN_STAT (ThinkCycles);
	currentthinker = FirstThinker;
	while (currentthinker)
	{
		if (!IndependentThinker(currentthinker))
		{
			currentthinker->RunThink();
			currentthinker->PostThink();
		}
		currentthinker = currentthinker->m_Next;
	}
	END_STAT (ThinkCycles);
	P_CheckMusicChange();
}

void *DThinker::operator new (size_t size)
{
	return Z_Malloc<void>(size, PU_LEVSPEC, nullptr);
}

// Deallocation is lazy -- it will not actually be freed
// until its thinking turn comes up.
void DThinker::operator delete (void *mem)
{
	Z_Free(mem);
}

bool P_ThinkerIsPlayerType(DThinker* thinker)
{
	if (thinker == nullptr)
		return false;

	return thinker->IsKindOf(RUNTIME_CLASS(AActor)) and static_cast<AActor*>(thinker)->type == MT_PLAYER;
}

bool P_ThinkerIsFreecamType(DThinker* thinker)
{
	if (thinker == nullptr)
		return false;

	return thinker->IsKindOf(RUNTIME_CLASS(AActor)) and static_cast<AActor*>(thinker)->type == MT_FREECAM;
}

