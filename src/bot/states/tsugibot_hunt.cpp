/*
*
*   This program is free software; you can redistribute it and/or modify it
*   under the terms of the GNU General Public License as published by the
*   Free Software Foundation; either version 2 of the License, or (at
*   your option) any later version.
*
*   This program is distributed in the hope that it will be useful, but
*   WITHOUT ANY WARRANTY; without even the implied warranty of
*   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
*   General Public License for more details.
*
*   You should have received a copy of the GNU General Public License
*   along with this program; if not, write to the Free Software Foundation,
*   Inc., 59 Temple Place, Suite 330, Boston, MA  02111-1307  USA
*
*   In addition, as a special exception, the author gives permission to
*   link the code of this program with the Half-Life Game Engine ("HL
*   Engine") and Modified Game Libraries ("MODs") developed by Valve,
*   L.L.C ("Valve").  You must obey the GNU General Public License in all
*   respects for all of the code used other than the HL Engine and MODs
*   from Valve.  If you modify this file, you may extend this exception
*   to your version of the file, but you are not obligated to do so.  If
*   you do not wish to do so, delete this exception statement from your
*   version.
*
*/

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

// Begin the hunt
void HuntState::OnEnter(CTsugiBot *me)
{
	// lurking death
	if (me->IsUsingKnife() && !me->IsHurrying())
		me->Walk();
	else
		me->Run();

	me->StandUp();
	me->SetDisposition(CTsugiBot::ENGAGE_AND_INVESTIGATE);
	me->SetTask(CTsugiBot::SEEK_AND_DESTROY);
	me->DestroyPath();
}

// Hunt down our enemies
void HuntState::OnUpdate(CTsugiBot *me)
{
	// if we've been hunting for a long time, drop into Idle for a moment to
	// select something else to do
	const float huntingTooLongTime = 30.0f;
	if (gpGlobals->time - me->GetStateTimestamp() > huntingTooLongTime)
	{
		// stop being a rogue and do the scenario, since there must not be many enemies left to hunt
		me->PrintIfWatched("Giving up hunting, and being a rogue\n");
		me->SetRogue(false);
		me->Idle();
		return;
	}

	// listen for enemy noises
	if (me->ShouldInvestigateNoise())
	{
		me->InvestigateNoise();
		return;
	}

	// keep an eye out for items on the way. Fast paced games are won by the
	// better armed: when we only have weak guns, or are hurt, anything goes.
	if (m_scavengeCheckTimer.IsElapsed())
	{
		m_scavengeCheckTimer.Start(RANDOM_FLOAT(1.0f, 2.0f));

		const float needyScore = 10.0f;
		const float worthDetourScore = 20.0f;
		const float hurtHealth = 60.0f;
		bool needy = IsPoorlyArmed(me) || me->pev->health < hurtHealth;

		if (me->TryToScavenge(needy ? needyScore : worthDetourScore))
			return;
	}

	// look around
	me->UpdateLookAround();

	// if we have reached our destination area, pick a new one
	// if our path fails, pick a new one
	// (wait for the repath throttle, or every pick would be wasted)
	if ((me->GetLastKnownArea() == m_huntArea || me->UpdatePathMovement() != CTsugiBot::PROGRESSING) && me->IsRepathAllowed())
	{
		const int team = NavTeamIndex(me->GetTeam());

		// we stopped without standing in the area we wanted: it can't be reached
		// from here. Count it as cleared, or it stays the "oldest" area forever and
		// we'd keep picking it, walking to the closest reachable spot, and stalling.
		if (m_huntArea && me->GetLastKnownArea() != m_huntArea)
			m_huntArea->SetClearedTimestamp(team);

		// the area we're standing in is cleared too
		if (me->GetLastKnownArea())
			me->GetLastKnownArea()->SetClearedTimestamp(team);

		m_huntArea = nullptr;
		float oldest = 0.0f;

		int areaCount = 0;
		const float minSize = 150.0f;
		for (auto area : TheNavAreaList)
		{
			areaCount++;

			// skip the small areas
			const Extent *extent = area->GetExtent();
			if (extent->hi.x - extent->lo.x < minSize || extent->hi.y - extent->lo.y < minSize)
				continue;

			// don't pick where we already are
			if (area == me->GetLastKnownArea())
				continue;

			// nor a room behind a door that never opens
			if (NavDoor_IsSealedOff(area))
				continue;

			// keep track of the least recently cleared area
			real_t age = gpGlobals->time - area->GetClearedTimestamp(team);

			// in free for all every bot shares the same "team" memory - add some
			// randomness so they spread out over the map instead of forming a conga line
			if (me->GetTeam() == 0)
				age *= RANDOM_FLOAT(0.5f, 1.5f);

			if (age > oldest)
			{
				oldest = age;
				m_huntArea = area;
			}
		}

		// if all the areas were too small, pick one at random
		if (!m_huntArea && areaCount > 0)
		{
			int which = RANDOM_LONG(0, areaCount - 1);
			for (auto area : TheNavAreaList)
			{
				if (which-- == 0)
				{
					m_huntArea = area;
					break;
				}
			}

			if (m_huntArea && NavDoor_IsSealedOff(m_huntArea))
				m_huntArea = nullptr;
		}

		if (m_huntArea)
		{
			// create a new path to a far away area of the map
			// unreachable areas (another floor with no way up, say) fail here, or end the
			// path somewhere else - mark the goal cleared now so the next pick is a different one
			if (!me->ComputePath(m_huntArea, nullptr, SAFEST_ROUTE) || me->GetPathEndArea() != m_huntArea)
			{
				me->PrintIfWatched("Hunt area is unreachable, skipping it\n");
				m_huntArea->SetClearedTimestamp(team);
			}
		}
	}

	// cover long open stretches with the kick of a charged gauss shot
	me->UpdateGaussJump();
}

// Done hunting
void HuntState::OnExit(CTsugiBot *me)
{
	me->CancelGaussJump();
}
