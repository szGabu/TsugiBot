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

// Face the entity and "use" it
// NOTE: This state assumes we are standing in range of the entity to be used, with no obstructions.
void UseEntityState::OnEnter(CTsugiBot *me)
{
	;
}

void UseEntityState::OnUpdate(CTsugiBot *me)
{
	// the entity may be gone, or we can't manage to face it - time out of this state
	const float useTimeout = 5.0f;
	if (!m_entity.IsValid() || gpGlobals->time - me->GetStateTimestamp() > useTimeout)
	{
		me->Idle();
		return;
	}

	// look at the entity
	Vector pos = UTIL_ComputeOrigin(m_entity);
	// brush entities (buttons, doors) are aimed at their center, others a bit above their origin
	if (m_entity->v.solid != SOLID_BSP)
		pos.z += HumanHeight * 0.5f;
	me->SetLookAt("Use entity", &pos, PRIORITY_HIGH);

	// if we are looking at the entity, "use" it and exit
	if (me->IsLookingAtPosition(&pos))
	{
		me->UseEnvironment();
		me->Idle();
	}
}

void UseEntityState::OnExit(CTsugiBot *me)
{
	me->ClearLookAt();
	me->ResetStuckMonitor();
}
