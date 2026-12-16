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

// Return the number of bots following the given player
int GetBotFollowCount(edict_t *pLeader)
{
	int count = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);

		if (!pPlayer || !IsPlayerAlive(pPlayer))
			continue;

		CTsugiBot *pBot = TheTsugiBots()->GetBot(pPlayer);
		if (pBot && pBot->GetFollowLeader() == pLeader)
			count++;
	}

	return count;
}

// Change movement speed to walking
void CTsugiBot::Walk()
{
	// fast paced games never walk
	if (!TheGameKind().allowWalk)
	{
		Run();
		return;
	}

	if (m_mustRunTimer.IsElapsed())
	{
		CBot::Walk();
		return;
	}

	// must run
	Run();
}

// Return true if jump was started.
// This is extended from the base jump to disallow jumping when in a crouch area.
bool CTsugiBot::Jump(bool mustJump)
{
	// prevent jumping if we're crouched, unless we're in a crouchjump area - jump wins
	bool inCrouchJumpArea = (m_lastKnownArea &&
		(m_lastKnownArea->GetAttributes() & NAV_CROUCH) &&
		!(m_lastKnownArea->GetAttributes() & NAV_JUMP));

	if (inCrouchJumpArea)
	{
		return false;
	}

	return CBot::Jump(mustJump);
}

// Return true if line segment intersects rectangular volume
bool IsIntersectingBox(const Vector &start, const Vector &end, const Vector &boxMin, const Vector &boxMax)
{
	constexpr auto HI_X = BIT(1);
	constexpr auto LO_X = BIT(2);

	constexpr auto HI_Y = BIT(3);
	constexpr auto LO_Y = BIT(4);

	constexpr auto HI_Z = BIT(5);
	constexpr auto LO_Z = BIT(6);

	unsigned char startFlags = 0;
	unsigned char endFlags = 0;

	// classify start point
	if (start.x < boxMin.x)
		startFlags |= LO_X;
	else if (start.x > boxMax.x)
		startFlags |= HI_X;

	if (start.y < boxMin.y)
		startFlags |= LO_Y;
	else if (start.y > boxMax.y)
		startFlags |= HI_Y;

	if (start.z < boxMin.z)
		startFlags |= LO_Z;
	else if (start.z > boxMax.z)
		startFlags |= HI_Z;

	// classify end point
	if (end.x < boxMin.x)
		endFlags |= LO_X;
	else if (end.x > boxMax.x)
		endFlags |= HI_X;

	if (end.y < boxMin.y)
		endFlags |= LO_Y;
	else if (end.y > boxMax.y)
		endFlags |= HI_Y;

	if (end.z < boxMin.z)
		endFlags |= LO_Z;
	else if (end.z > boxMax.z)
		endFlags |= HI_Z;

	// trivial reject
	if (startFlags & endFlags)
		return false;

	// TODO: Do exact line/box intersection check
	return true;
}

// Invoked when injured by something
// NOTE: We dont want to directly call Attack() here, or the bots will have super-human reaction times when injured
void CTsugiBot::OnTakeDamage(edict_t *pAttacker, float flDamage)
{
	if (!pAttacker || pAttacker == edict())
		return;

	if (!(pAttacker->v.flags & FL_CLIENT) && !IsMonsterEdict(pAttacker))
		return;

	if (!IsEnemy(pAttacker))
		return;

	// Track previous attacker so we don't try to panic multiple times for a shotgun blast
	edict_t *lastAttacker = m_attacker;
	float lastAttackedTimestamp = m_attackedTimestamp;

	// keep track of our last attacker
	m_attacker = pAttacker;
	m_attackedTimestamp = gpGlobals->time;

	if (!IsSurprised() && (m_attacker != lastAttacker || m_attackedTimestamp != lastAttackedTimestamp))
	{
		// being hurt by an enemy we can't see causes panic
		if (!IsVisible(pAttacker, CHECK_FOV))
		{
			bool bPanic = false;

			// if not attacking anything, look around to try to find attacker
			if (!IsAttacking())
			{
				bPanic = true;
			}
			else if (!IsEnemyVisible())
			{
				// can't see our current enemy, panic to acquire new attacker
				bPanic = true;
			}

			if (!bPanic)
			{
				float invSkill = 1.0f - GetProfile()->GetSkill();
				float panicChance = invSkill * invSkill * 50.0f;

				if (panicChance > RANDOM_FLOAT(0, 100))
					bPanic = true;
			}

			if (bPanic)
				Panic(pAttacker);
		}
	}
}

// Invoked when killed
void CTsugiBot::OnKilled(edict_t *pKiller)
{
	PrintIfWatched("Killed( attacker = %s )\n", pKiller ? STRING(pKiller->v.netname) : "world");

	// increase the danger where we died
	const float deathDanger = 1.0f;
	const float deathDangerRadius = 500.0f;
	IncreaseDangerNearby(NavTeamIndex(GetTeam()), deathDanger, m_lastKnownArea, &pev->origin, deathDangerRadius);

	StopAttacking();
	StopChargingWeapon();
	DestroyPath();
	ClearMovement();
}

// When bot is touched by another entity.
void CTsugiBot::OnTouch(edict_t *pOther)
{
	if (!IsValidEdict(pOther))
		return;

	// if we have touched a higher-priority player, make way
	if (pOther->v.flags & FL_CLIENT)
	{
		// get priority of other player
		unsigned int otherPri = TheTsugiBots()->GetPlayerPriority(pOther);

		// get our priority
		unsigned int myPri = TheTsugiBots()->GetPlayerPriority(edict());

		// if our priority is better, don't budge
		if (myPri < otherPri)
			return;

		// they are higher priority - make way, unless we're already making way for someone more important
		if (m_avoid.IsValid())
		{
			unsigned int avoidPri = TheTsugiBots()->GetPlayerPriority(m_avoid);
			if (avoidPri < otherPri)
				return;
		}

		m_avoid = pOther;
		m_avoidTimestamp = gpGlobals->time;
		return;
	}

	// If we won't be able to break it, don't try
	if (pOther->v.takedamage != DAMAGE_YES)
		return;

	if (IsAttacking())
		return;

	// See if it's breakable
	if (FClassnameIs(&pOther->v, "func_breakable") || FClassnameIs(&pOther->v, "func_pushable"))
	{
		// "only trigger" breakables can't be shot
		if (pOther->v.spawnflags & 1)
			return;

		Vector center = (pOther->v.absmax + pOther->v.absmin) / 2.0f;
		bool breakIt = true;

		if (m_pathLength)
		{
			Vector goal = m_goalPosition + Vector(0, 0, HalfHumanHeight);
			breakIt = IsIntersectingBox(pev->origin, goal, pOther->v.absmin, pOther->v.absmax);
		}

		if (breakIt)
		{
			// it's breakable - try to shoot it.
			SetLookAt("Breakable", &center, PRIORITY_HIGH, 0.2, 0, 5.0);

			if (IsUsingGrenade())
			{
				EquipBestWeapon();
				return;
			}

			PrimaryAttack();
		}
	}
}

bool CTsugiBot::IsBusy() const
{
	if (IsAttacking() ||
		GetTask() == USE_ENTITY ||
		IsSniping())
	{
		return true;
	}

	return false;
}

void CTsugiBot::BotDeathThink()
{
	;
}

edict_t *CTsugiBot::FindNearbyPlayer()
{
	edict_t *pPlayer = nullptr;
	Vector vecSrc = pev->origin;
	const float flRadius = 800.0f;

	while ((pPlayer = UTIL_FindEdictInSphere(pPlayer, vecSrc, flRadius)))
	{
		if (pPlayer == edict() || !(pPlayer->v.flags & FL_CLIENT))
			continue;

		if (!(pPlayer->v.flags & FL_FAKECLIENT))
			continue;

		return pPlayer;
	}

	return nullptr;
}

// Assign given player as our current enemy to attack
void CTsugiBot::SetEnemy(edict_t *pEnemy)
{
	if (m_enemy != pEnemy)
	{
		m_enemy = pEnemy;
		m_currentEnemyAcquireTimestamp = gpGlobals->time;
	}
}

// If we are not on the navigation mesh (m_currentArea == nullptr),
// move towards last known area.
// Return false if off mesh.
bool CTsugiBot::StayOnNavMesh()
{
	if (m_currentArea)
		return true;

	// move back onto the area map

	// if we have no lastKnownArea, we probably started off
	// of the nav mesh - find the closest nav area and use it
	CNavArea *goalArea;
	if (!m_currentArea && !m_lastKnownArea)
	{
		goalArea = TheNavAreaGrid.GetNearestNavArea(&pev->origin);
		PrintIfWatched("Started off the nav mesh - moving to closest nav area...\n");
	}
	else
	{
		goalArea = m_lastKnownArea;
		PrintIfWatched("Getting out of NULL area...\n");
	}

	if (goalArea)
	{
		Vector pos;
		goalArea->GetClosestPointOnArea(&pev->origin, &pos);

		// move point into area
		Vector to = pos - pev->origin;
		to.NormalizeInPlace();

		// how far to "step into" an area - must be less than min area size
		const float stepInDist = 5.0f;
		pos = pos + (stepInDist * to);

		MoveTowardsPosition(&pos);
	}

	// if we're stuck, try to get un-stuck
	// do stuck movements last, so they override normal movement
	if (m_isStuck)
	{
		Wiggle();
	}

	return false;
}


void CTsugiBot::Panic(edict_t *pEnemy)
{
	if (IsSurprised())
		return;

	Vector2D dir(BotCOS(pev->v_angle.y), BotSIN(pev->v_angle.y));
	Vector2D perp(-dir.y, dir.x);
	Vector spot;

	if (GetProfile()->GetSkill() >= 0.5f)
	{
		Vector2D toEnemy = (pEnemy->v.origin - pev->origin).Make2D();
		toEnemy.NormalizeInPlace();

		float along = DotProduct(toEnemy, dir);

		float c45 = 0.7071f;
		float size = 100.0f;

		real_t shift = RANDOM_FLOAT(-75.0, 75.0);

		if (along > c45)
		{
			spot.x = pev->origin.x + dir.x * size + perp.x * shift;
			spot.y = pev->origin.y + dir.y * size + perp.y * shift;
		}
		else if (along < -c45)
		{
			spot.x = pev->origin.x - dir.x * size + perp.x * shift;
			spot.y = pev->origin.y - dir.y * size + perp.y * shift;
		}
		else if (DotProduct(toEnemy, perp) > 0.0)
		{
			spot.x = pev->origin.x + perp.x * size + dir.x * shift;
			spot.y = pev->origin.y + perp.y * size + dir.y * shift;
		}
		else
		{
			spot.x = pev->origin.x - perp.x * size + dir.x * shift;
			spot.y = pev->origin.y - perp.y * size + dir.y * shift;
		}
	}
	else
	{
		const float offset = 200.0f;
		real_t side = RANDOM_FLOAT(-offset, offset) * 2.0f;

		spot.x = pev->origin.x - dir.x * offset + perp.x * side;
		spot.y = pev->origin.y - dir.y * offset + perp.y * side;
	}

	spot.z = pev->origin.z + RANDOM_FLOAT(-50.0, 50.0);

	// we are stunned for a moment
	m_surpriseDelay = RANDOM_FLOAT(0.1, 0.2);
	m_surpriseTimestamp = gpGlobals->time;

	SetLookAt("Panic", &spot, PRIORITY_HIGH, 0, 0, 5.0);
	PrintIfWatched("Aaaah!\n");
}

// Return last enemy that hurt us
edict_t *CTsugiBot::GetAttacker() const
{
	if (m_attacker && IsCombatantAlive(m_attacker))
		return m_attacker;

	return nullptr;
}

// Immediately jump off of our ladder, if we're on one
void CTsugiBot::GetOffLadder()
{
	if (IsUsingLadder())
	{
		Jump(MUST_JUMP);
		DestroyPath();
	}
}

// Return time when given spot was last checked
float CTsugiBot::GetHidingSpotCheckTimestamp(HidingSpot *spot) const
{
	for (int i = 0; i < m_checkedHidingSpotCount; i++)
	{
		if (m_checkedHidingSpot[i].spot->GetID() == spot->GetID())
			return m_checkedHidingSpot[i].timestamp;
	}

	return -999999.9f;
}

// Set the timestamp of the given spot to now.
// If the spot is not in the set, overwrite the least recently checked spot.
void CTsugiBot::SetHidingSpotCheckTimestamp(HidingSpot *spot)
{
	int leastRecent = 0;
	float leastRecentTime = gpGlobals->time + 1.0f;

	for (int i = 0; i < m_checkedHidingSpotCount; i++)
	{
		// if spot is in the set, just update its timestamp
		if (m_checkedHidingSpot[i].spot->GetID() == spot->GetID())
		{
			m_checkedHidingSpot[i].timestamp = gpGlobals->time;
			return;
		}

		// keep track of least recent spot
		if (m_checkedHidingSpot[i].timestamp < leastRecentTime)
		{
			leastRecentTime = m_checkedHidingSpot[i].timestamp;
			leastRecent = i;
		}
	}

	// if there is room for more spots, append this one
	if (m_checkedHidingSpotCount < MAX_CHECKED_SPOTS)
	{
		m_checkedHidingSpot[m_checkedHidingSpotCount].spot = spot;
		m_checkedHidingSpot[m_checkedHidingSpotCount].timestamp = gpGlobals->time;
		m_checkedHidingSpotCount++;
	}
	else
	{
		// replace the least recent spot
		m_checkedHidingSpot[leastRecent].spot = spot;
		m_checkedHidingSpot[leastRecent].timestamp = gpGlobals->time;
	}
}

// Return true if we are outnumbered by enemies
bool CTsugiBot::IsOutnumbered() const
{
	return (GetNearbyFriendCount() < GetNearbyEnemyCount() - 1) ? true : false;
}

// Return number of enemies we are outnumbered by
int CTsugiBot::OutnumberedCount() const
{
	if (IsOutnumbered())
	{
		return (GetNearbyEnemyCount() - 1) - GetNearbyFriendCount();
	}

	return 0;
}

// Sets our current disposition
void CTsugiBot::SetDisposition(DispositionType disposition)
{
	m_disposition = disposition;

	if (m_disposition != IGNORE_ENEMIES)
	{
		m_ignoreEnemiesTimer.Invalidate();
	}
}

// Return our current disposition
CTsugiBot::DispositionType CTsugiBot::GetDisposition() const
{
	if (!m_ignoreEnemiesTimer.IsElapsed())
		return IGNORE_ENEMIES;

	return m_disposition;
}

// Ignore enemies for a short durationy
void CTsugiBot::IgnoreEnemies(float duration)
{
	m_ignoreEnemiesTimer.Start(duration);
}

// Increase morale one step
void CTsugiBot::IncreaseMorale()
{
	if (m_morale < EXCELLENT)
	{
		m_morale = static_cast<MoraleType>(m_morale + 1);
	}
}

// Decrease morale one step
void CTsugiBot::DecreaseMorale()
{
	if (m_morale > TERRIBLE)
	{
		m_morale = static_cast<MoraleType>(m_morale - 1);
	}
}

// Return true if we are acting like a rogue (not listening to teammates, not doing scenario goals)
// TODO: Account for morale
bool CTsugiBot::IsRogue() const
{
	if (!TheTsugiBots()->AllowRogues())
		return false;

	// periodically re-evaluate our rogue status
	if (m_rogueTimer.IsElapsed())
	{
		m_rogueTimer.Start(RANDOM_FLOAT(10, 30));

		// our chance of going rogue is inversely proportional to our teamwork attribute
		const float rogueChance = 100.0f * (1.0f - GetProfile()->GetTeamwork());

		m_isRogue = (RANDOM_FLOAT(0, 100) < rogueChance);
	}

	return m_isRogue;
}

// Return true if we are in a hurry
bool CTsugiBot::IsHurrying() const
{
	return !m_hurryTimer.IsElapsed();
}

// Return true if we haven't seen an enemy for "a long time"
bool CTsugiBot::HasNotSeenEnemyForLongTime() const
{
	const float longTime = 30.0f;
	return (GetTimeSinceLastSawEnemy() > longTime);
}

// Do a breadth-first search to find a good retreat spot.
// Don't pick a spot that a Player is currently occupying.
const Vector *FindNearbyRetreatSpot(CTsugiBot *me, float maxRange)
{
	CNavArea *area = me->GetLastKnownArea();
	if (!area)
		return nullptr;

	// collect spots that enemies cannot see
	CollectRetreatSpotsFunctor collector(me, maxRange);
	SearchSurroundingAreas(area, &me->pev->origin, collector, maxRange);

	if (collector.m_count == 0)
		return nullptr;

	// select a hiding spot at random
	int which = RANDOM_LONG(0, collector.m_count - 1);
	return collector.m_spot[which];
}

// Remove all occurrences of a given area from the path list
void CTsugiBot::RemovePath(CNavArea *area)
{
	int i = 0;
	while (i < m_pathLength)
	{
		if (m_path[i].area == area)
		{
			// If this area is linked to a ladder, clear the reference
			if (m_path[i].ladder == m_pathLadder)
				m_pathLadder = nullptr;

			m_pathLength--;

			// adjust the current path index if the removed element is being used
			if (i == m_pathIndex)
			{
				if (i > 0)
					m_pathIndex = i - 1;
				else
					m_pathIndex = 0;
			}

			if (m_pathLength != i)
				Q_memmove(&m_path[i], &m_path[i + 1], (m_pathLength - i) * sizeof(m_path[0]));

			// clear the slot
			Q_memset(&m_path[m_pathLength], 0, sizeof(m_path[m_pathLength]));
		}
		else
		{
			i++;
		}
	}
}

// Remove a hiding spot from the checked spots list
void CTsugiBot::RemoveHidingSpot(HidingSpot *spot)
{
	int i = 0;
	while (i < m_checkedHidingSpotCount)
	{
		if (m_checkedHidingSpot[i].spot == spot)
		{
			m_checkedHidingSpotCount--;

			if (m_checkedHidingSpotCount != i)
				Q_memmove(&m_checkedHidingSpot[i], &m_checkedHidingSpot[i + 1], (m_checkedHidingSpotCount - i) * sizeof(m_checkedHidingSpot[0]));

			// clear the slot
			Q_memset(&m_checkedHidingSpot[m_checkedHidingSpotCount], 0, sizeof(m_checkedHidingSpot[m_checkedHidingSpotCount]));
		}
		else
		{
			i++;
		}
	}
}

// Handle navigation-related cleanup when a nav area, spot, or encounter is destroyed
void CTsugiBot::OnDestroyNavDataNotify(NavNotifyDestroyType navNotifyType, void *dead)
{
	switch (navNotifyType)
	{
	case NAV_NOTIFY_DESTROY_AREA:
	{
		CNavArea *area = static_cast<CNavArea *>(dead);

		// If the destroyed area was linked to a spot encounter, clear it
		if (m_spotEncounter)
		{
			if (m_spotEncounter->from.area == area || m_spotEncounter->to.area == area)
				m_spotEncounter = nullptr;
		}

		RemovePath(area);

		// Invalidate any references to the destroyed area

		if (m_noiseArea == area)
			m_noiseArea = nullptr;

		if (m_currentArea == area)
			m_currentArea = nullptr;

		if (m_lastKnownArea == area)
			m_lastKnownArea = nullptr;

		if (m_hideState.GetSearchArea() == area)
			m_hideState.SetSearchArea(nullptr);

		if (m_huntState.GetHuntArea() == area)
			m_huntState.ClearHuntArea();

		break;
	}
	case NAV_NOTIFY_DESTROY_SPOT_ENCOUNTER:
	{
		CNavArea *area = static_cast<CNavArea *>(dead);

		// Remove the encounter if it references the destroyed area
		if (m_spotEncounter && area->HasSpotEncounter(m_spotEncounter))
			m_spotEncounter = nullptr;

		break;
	}
	case NAV_NOTIFY_DESTROY_SPOT:
	{
		HidingSpot *spot = static_cast<HidingSpot *>(dead);

		// Remove the destroyed hiding spot from the spot order list
		if (m_spotEncounter)
		{
			SpotOrderList &spotOrderList = m_spotEncounter->spotList;
			spotOrderList.erase(std::remove_if(spotOrderList.begin(), spotOrderList.end(), [&](SpotOrder &spotOrder) {
					return spotOrder.spot == spot;
				}
			), spotOrderList.end());
		}

		RemoveHidingSpot(spot);
		break;
	}
	}
}

// While dead: most Half-Life mods respawn a player when it presses a button
// after the death animation. Press attack about once a second until we live again.
void CTsugiBot::DeadUpkeep()
{
	if (IsAlive())
		return;

	ResetCommand();

	// spectators and players waiting for the next round don't need to press anything
	if (!(pev->flags & FL_SPECTATOR) && gpGlobals->time >= m_respawnPressTimestamp)
	{
		m_respawnPressTimestamp = gpGlobals->time + RANDOM_FLOAT(0.8f, 1.5f);
		PrimaryAttack();
	}

	ExecuteCommand();
}
