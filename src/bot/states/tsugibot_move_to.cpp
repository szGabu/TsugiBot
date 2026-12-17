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

// Move to a potentially far away position.
void MoveToState::OnEnter(CTsugiBot *me)
{
	if (me->IsUsingKnife() && !me->IsHurrying())
		me->Walk();
	else
		me->Run();

	// chasing an enemy: get there as quick as we can
	RouteType route = m_routeType;
	if (me->GetTask() == CTsugiBot::MOVE_TO_LAST_KNOWN_ENEMY_POSITION)
		route = FASTEST_ROUTE;

	// build path to, or nearly to, goal position
	me->ComputePath(TheNavAreaGrid.GetNavArea(&m_goalPosition), &m_goalPosition, route);
}

// Move to a potentially far away position.
void MoveToState::OnUpdate(CTsugiBot *me)
{
	// assume that we are paying attention and close enough to know our enemy died
	if (me->GetTask() == CTsugiBot::MOVE_TO_LAST_KNOWN_ENEMY_POSITION)
	{
		// TODO: Account for reaction time so we take some time to realized the enemy is dead
		edict_t *pVictim = me->GetTaskEntity();
		if (!pVictim || !IsCombatantAlive(pVictim))
		{
			me->PrintIfWatched("The enemy I was chasing was killed - giving up.\n");
			me->Idle();
			return;
		}
	}

	// look around
	me->UpdateLookAround();

	// walking up to something we want to "use" (a button, a door, a healthcharger...)
	if (me->GetTask() == CTsugiBot::USE_ENTITY)
	{
		edict_t *pEntity = me->GetGoalEntity();
		if (!pEntity)
		{
			me->Idle();
			return;
		}

		if (!me->IsUsingLadder())
		{
			Vector pos = UTIL_ComputeOrigin(pEntity);
			Vector to = pos - me->pev->origin;

			// look at it as we approach
			const float watchRange = 100.0f;
			if (to.IsLengthLessThan(watchRange))
			{
				me->SetLookAt("Use target", &pos, PRIORITY_LOW, 0.5f);

				// check if we are close enough to use it
				const float useRange = 64.0f - 14.0f;	// player use radius, with a fudge factor
				if (to.IsLengthLessThan(useRange))
				{
					me->UseEntity(pEntity);
					return;
				}
			}
		}
	}

	if (me->UpdatePathMovement() != CTsugiBot::PROGRESSING)
	{
		// reached destination
		if (me->GetTask() == CTsugiBot::MOVE_TO_LAST_KNOWN_ENEMY_POSITION)
		{
			edict_t *pVictim = me->GetTaskEntity();
			if (pVictim && IsCombatantAlive(pVictim))
			{
				// if we got here and haven't re-acquired the enemy, we lost him
				me->PrintIfWatched("Lost my enemy\n");
			}
		}

		// default behavior when destination is reached
		me->Idle();
		return;
	}
}

void MoveToState::OnExit(CTsugiBot *me)
{
	// reset to run in case we were walking near our goal position
	me->Run();
	me->SetDisposition(CTsugiBot::ENGAGE_AND_INVESTIGATE);
}
