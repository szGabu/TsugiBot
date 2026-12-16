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

// range for snipers to select a hiding spot
const float sniperHideRange = 2000.0f;

// The Idle state.
// We never stay in the Idle state - it is a "home base" for the state machine that
// does various checks to determine what we should do next.
void IdleState::OnEnter(CTsugiBot *me)
{
	me->DestroyPath();
	me->SetEnemy(nullptr);

	// lurking death
	if (me->IsUsingKnife() && !me->IsHurrying())
		me->Walk();

	// Since Idle assigns tasks, we assume that coming back to Idle means our task is complete
	me->SetTask(CTsugiBot::SEEK_AND_DESTROY);
	me->SetDisposition(CTsugiBot::ENGAGE_AND_INVESTIGATE);
}

// Determine what we should do next
void IdleState::OnUpdate(CTsugiBot *me)
{
	// all other states assume GetLastKnownArea() is valid, ensure that it is
	if (!me->GetLastKnownArea() && me->StayOnNavMesh() == false)
		return;

	// zombies never leave the Idle state
	if (cv_bot_zombie.value > 0.0f)
	{
		me->ResetStuckMonitor();
		return;
	}

	// make sure we are holding something useful
	me->EquipBestWeapon();

	// if we were following someone, continue following them
	if (me->IsFollowing())
	{
		me->ContinueFollowing();
		return;
	}

	// if we have a sniper rifle, we sometimes like to camp
	const float sniperCampChance = ((me->GetTeam() != 0 && me->GetFriendsRemaining()) ? 25.0f : 10.0f) * TheGameKind().sniperCampScale;
	if (me->IsSniper() && RANDOM_FLOAT(0, 100.0f) < sniperCampChance)
	{
		me->SetTask(CTsugiBot::MOVE_TO_SNIPER_SPOT);
		me->Hide(me->GetLastKnownArea(), RANDOM_FLOAT(10.0f, 30.0f), sniperHideRange);
		me->SetDisposition(CTsugiBot::OPPORTUNITY_FIRE);
		me->PrintIfWatched("Sniping!\n");
		return;
	}

	// the lower our morale gets, the more we want to sit in a corner and wait for them to come to us
	if (!me->IsRogue() && me->GetMorale() < CTsugiBot::NEUTRAL)
	{
		float campChance = -15.0f * me->GetMorale() * TheGameKind().lowMoraleCampScale;
		if (RANDOM_FLOAT(0.0f, 100.0f) < campChance)
		{
			me->SetTask(CTsugiBot::HOLD_POSITION);
			me->PrintIfWatched("Morale is low, holding position\n");

			float holdRange = 750.0f + 250.0f * (me->GetMorale() + 3);
			me->Hide(me->GetLastKnownArea(), RANDOM_FLOAT(10.0f, 30.0f), holdRange);
			me->SetDisposition(CTsugiBot::OPPORTUNITY_FIRE);
			return;
		}
	}

	// fast paced games: pick up weapons, ammo, armor and health lying around
	if (me->TryToScavenge())
		return;

	// if we have nothing special to do, go hunting for enemies
	me->Hunt();
}
