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

// Lightweight maintenance, invoked frequently
void CTsugiBot::Upkeep()
{
	if (TheTsugiBots()->IsLearningMap() || !IsAlive())
		return;

	if (m_isRapidFiring)
		TogglePrimaryAttack();

	// aiming must be smooth - update often
	if (IsAimingAtEnemy())
	{
		UpdateAimOffset();

		// aim at enemy, if he's still alive
		if (m_enemy.IsValid())
		{
			float feetOffset = pev->origin.z - GetFeetZ();

			if (IsEnemyVisible() && IsMonsterEdict(m_enemy))
			{
				// always the center of mass, the middle of the model in its
				// current animation (not the hull, which often doesn't fit it)
				Vector mins, maxs;
				MonsterBodyBounds(m_enemy, &mins, &maxs);
				Vector center = (mins + maxs) * 0.5f;

				// monsters move by stepping their origin, so their velocity
				// is usually zero: lead with it only when there is one
				if (GetProfile()->GetSkill() > 0.5f)
				{
					const float k = 3.0f;
					m_aimSpot = (m_enemy->v.velocity - pev->velocity) * g_flBotCommandInterval * k + center;
				}
				else
					m_aimSpot = center;

				// splash weapons go for the feet, lobbed over the distance
				const float lift = GetProjectileLift(GetActiveWeapon(), (center - pev->origin).Length());
				if (lift > 0.0f)
					m_aimSpot.z = mins.z + lift;
				else if (!IsEnemyPartVisible(CHEST))
				{
					// the center of mass is behind cover: only the top or the
					// bottom shows (the same spots IsMonsterVisible() tests)
					const float inset = Q_min(8.0f, (maxs.z - mins.z) * 0.25f);
					if (IsEnemyPartVisible(HEAD))
						m_aimSpot.z = maxs.z - inset;
					else if (IsEnemyPartVisible(FEET))
						m_aimSpot.z = mins.z + inset;
				}
			}
			else if (IsEnemyVisible())
			{
				if (GetProfile()->GetSkill() > 0.5f)
				{
					const float k = 3.0f;
					m_aimSpot = (m_enemy->v.velocity - pev->velocity) * g_flBotCommandInterval * k + m_enemy->v.origin;
				}
				else
					m_aimSpot = m_enemy->v.origin;

				bool aimBlocked = false;
				const float sharpshooter = 0.8f;

				if (IsUsingExplosive() || IsUsingShotgun() || IsUsingMachinegun() || GetProfile()->GetSkill() < sharpshooter
					|| (IsActiveWeaponRecoilHigh() && !IsUsingPistol() && !IsUsingSniperRifle()))
				{
					if (IsEnemyPartVisible(CHEST))
					{
						// No headshots, go for the chest.
						aimBlocked = true;
					}
				}

				// lob our grenade launcher over the distance
				const float lift = GetProjectileLift(GetActiveWeapon(), (m_enemy->v.origin - pev->origin).Length());
				if (lift > 0.0f)
				{
					// a splash weapon is best at their feet
					m_aimSpot.z = m_enemy->v.origin.z - feetOffset + lift;
				}
				else if (aimBlocked)
					m_aimSpot.z -= feetOffset * 0.25f;

				else if (!IsEnemyPartVisible(HEAD))
				{
					if (IsEnemyPartVisible(CHEST))
					{
						m_aimSpot.z -= feetOffset * 0.5f;
					}
					else if (IsEnemyPartVisible(LEFT_SIDE))
					{
						Vector2D to = (m_enemy->v.origin - pev->origin).Make2D();
						to.NormalizeInPlace();

						m_aimSpot.x -= to.y * 16.0f;
						m_aimSpot.y += to.x * 16.0f;
						m_aimSpot.z -= feetOffset * 0.5f;
					}
					else if (IsEnemyPartVisible(RIGHT_SIDE))
					{
						Vector2D to = (m_enemy->v.origin - pev->origin).Make2D();
						to.NormalizeInPlace();

						m_aimSpot.x += to.y * 16.0f;
						m_aimSpot.y -= to.x * 16.0f;
						m_aimSpot.z -= feetOffset * 0.5f;
					}
					else // FEET
					{
						m_aimSpot.z -= (feetOffset + feetOffset);
					}
				}
			}
			else if (m_isChargeWallShot)
			{
				// our charge goes through the wall they're hiding behind
				m_aimSpot = CombatantCenter(m_enemy);
			}
			else
			{
				m_aimSpot = m_lastEnemyPosition;
			}

			// add in aim error
			m_aimSpot.x += m_aimOffset.x;
			m_aimSpot.y += m_aimOffset.y;
			m_aimSpot.z += m_aimOffset.z;

			Vector toEnemy = m_aimSpot - pev->origin;
			Vector idealAngle = UTIL_VecToAngles(toEnemy);

			idealAngle.x = 360.0 - idealAngle.x;
			SetLookAngles(idealAngle.y, idealAngle.x);
		}
	}
	else
	{
		if (m_lookAtSpotClearIfClose)
		{
			// dont look at spots just in front of our face - it causes erratic view rotation
			const float tooCloseRange = 100.0f;
			if ((m_lookAtSpot - pev->origin).IsLengthLessThan(tooCloseRange))
				m_lookAtSpotState = NOT_LOOKING_AT_SPOT;
		}

		switch (m_lookAtSpotState)
		{
		case NOT_LOOKING_AT_SPOT:
		{
			// look ahead
			SetLookAngles(m_lookAheadAngle, 0);
			break;
		}
		case LOOK_TOWARDS_SPOT:
		{
			UpdateLookAt();

			if (IsLookingAtPosition(&m_lookAtSpot, m_lookAtSpotAngleTolerance))
			{
				m_lookAtSpotState = LOOK_AT_SPOT;
				m_lookAtSpotTimestamp = gpGlobals->time;
			}
			break;
		}
		case LOOK_AT_SPOT:
		{
			UpdateLookAt();

			if (m_lookAtSpotDuration >= 0.0f && gpGlobals->time - m_lookAtSpotTimestamp > m_lookAtSpotDuration)
			{
				m_lookAtSpotState = NOT_LOOKING_AT_SPOT;
				m_lookAtSpotDuration = 0.0f;
			}
			break;
		}
		}

		float driftAmplitude = 2.0f;

		// have view "drift" very slowly, so view looks "alive"
		if (IsUsingSniperRifle() && IsUsingScope())
		{
			driftAmplitude = 0.5f;
		}

		m_lookYaw += driftAmplitude * BotCOS(33.0f * gpGlobals->time);
		m_lookPitch += driftAmplitude * BotSIN(13.0f * gpGlobals->time);
	}

	// Don't update view angles at frozen state
	if (!(pev->flags & FL_FROZEN))
	{
		// view angles can change quickly
		UpdateLookAngles();
	}
}

// Heavyweight processing, invoked less often
void CTsugiBot::Update()
{
	// check if we are dead
	if (!IsAlive())
	{
		BotDeathThink();
		return;
	}

	// show line of fire
	if ((cv_bot_traceview.value == 100.0f && IsLocalPlayerWatchingMe()) || cv_bot_traceview.value == 101.0f)
	{
		UTIL_MakeVectors(pev->punchangle + pev->v_angle);

		if (!IsFriendInLineOfFire())
		{
			Vector vecAiming = gpGlobals->v_forward;
			Vector vecSrc = GetEyePosition();

			if (GetTeam() & 1)
				UTIL_DrawBeamPoints(vecSrc, vecSrc + 2000.0f * vecAiming, 1, 255, 0, 0);
			else
				UTIL_DrawBeamPoints(vecSrc, vecSrc + 2000.0f * vecAiming, 1, 0, 50, 255);
		}
	}

	//
	// Debug beam rendering
	//

	// show approach points
	if ((cv_bot_traceview.value == 2.0f && IsLocalPlayerWatchingMe()) || cv_bot_traceview.value == 3.0f)
		DrawApproachPoints();

	// show encounter spot data
	if ((cv_bot_traceview.value == 4.0f && IsLocalPlayerWatchingMe()) || cv_bot_traceview.value == 5.0f)
	{
		if (m_spotEncounter)
		{
			UTIL_DrawBeamPoints(m_spotEncounter->path.from, m_spotEncounter->path.to, 3, 0, 0, 255);

			Vector dir = m_spotEncounter->path.to - m_spotEncounter->path.from;
			float length = dir.NormalizeInPlace();

			for (auto &order : m_spotEncounter->spotList)
				UTIL_DrawBeamPoints(m_spotEncounter->path.from + order.t * length * dir, *order.spot->GetPosition(), 3, 0, 255, 255);
		}
	}

	// show path navigation data
	if (cv_bot_traceview.value == 1.0f && IsLocalPlayerWatchingMe())
	{
		Vector from = GetEyePosition();
		const float size = 50.0f;

		Vector arrow(size * float(Q_cos(m_lookAheadAngle * M_PI / 180.0f)), size * float(Q_sin(m_lookAheadAngle * M_PI / 180.0f)), 0.0f);
		UTIL_DrawBeamPoints(from, from + arrow, 1, 0, 255, 255);
		DrawPath();
	}

	if (cv_bot_stop.value != 0.0f)
		return;

	// check if we are stuck
	StuckCheck();

	// if our current 'noise' was heard a long time ago, forget it
	const float rememberNoiseDuration = 20.0f;
	if (m_noiseTimestamp > 0.0f && gpGlobals->time - m_noiseTimestamp > rememberNoiseDuration)
		ForgetNoise();

	// where are we
	if (!m_currentArea || !m_currentArea->Contains(&pev->origin))
		m_currentArea = TheNavAreaGrid.GetNavArea(&pev->origin);

	// track the last known area we were in
	if (m_currentArea && m_currentArea != m_lastKnownArea)
	{
		m_lastKnownArea = m_currentArea;

		// assume that we "clear" an area of enemies when we enter it
		m_currentArea->SetClearedTimestamp(NavTeamIndex(GetTeam()));
	}

	// update approach points
	const float recomputeApproachPointTolerance = 50.0f;
	if ((m_approachPointViewPosition - pev->origin).IsLengthGreaterThan(recomputeApproachPointTolerance))
	{
		ComputeApproachPoints();
		m_approachPointViewPosition = pev->origin;
	}

	if (cv_bot_show_nav.value > 0.0f && m_lastKnownArea)
		m_lastKnownArea->DrawConnectedAreas();

	// notice the items around us
	m_scavengeState.UpdateMemory(this);

	// Enemy acquisition and attack initiation
	// take a snapshot and update our reaction time queue
	UpdateReactionQueue();

	// "threat" may be the same as our current enemy
	edict_t *threat = GetRecognizedEnemy();
	if (threat)
	{
		// Decide if we should attack
		bool doAttack = false;
		switch (GetDisposition())
		{
		case IGNORE_ENEMIES:
		{
			// never attack
			doAttack = false;
			break;
		}
		case SELF_DEFENSE:
		{
			// attack if fired on
			doAttack = IsPlayerLookingAtMe(threat);

			// attack if enemy very close
			if (!doAttack)
			{
				const float selfDefenseRange = 750.0f;
				doAttack = (pev->origin - threat->v.origin).IsLengthLessThan(selfDefenseRange);
			}
			break;
		}
		case ENGAGE_AND_INVESTIGATE:
		case OPPORTUNITY_FIRE:
		{
			// normal combat range
			doAttack = true;
			break;
		}
		}

		if (doAttack)
		{
			if (!GetEnemy() || threat != GetEnemy() || !IsAttacking())
			{
				if (IsUsingKnife() && IsHiding())
				{
					// if hiding with a melee weapon, wait until threat is close
					const float knifeAttackRange = 250.0f;
					if ((pev->origin - threat->v.origin).IsLengthLessThan(knifeAttackRange))
						Attack(threat);
				}
				else
				{
					Attack(threat);
				}
			}
		}
		else
		{
			// dont attack, but keep track of nearby enemies
			SetEnemy(threat);
			m_isEnemyVisible = true;
		}

		// if we aren't attacking but we are being attacked, retaliate
		if (GetDisposition() != IGNORE_ENEMIES && !IsAttacking())
		{
			const float recentAttackDuration = 1.0f;
			if (GetTimeSinceAttacked() < recentAttackDuration)
			{
				// we may not be attacking our attacker, but at least we're not just taking it
				// (since m_attacker isn't reaction-time delayed, we can't directly use it)
				Attack(threat);
				PrintIfWatched("Ouch! Retaliating!\n");
			}
		}

		TheTsugiBots()->SetLastSeenEnemyTimestamp();
	}

	// Validate existing enemy, if any
	if (m_enemy.IsValid())
	{
		if (IsAwareOfEnemyDeath())
		{
			// we have noticed that our enemy has died
			m_enemy = nullptr;
			m_isEnemyVisible = false;
		}
		else
		{
			// check LOS to current enemy (chest & head), in case he's dead (GetNearestEnemy() only returns live players)
			// note we're not checking FOV - once we've acquired an enemy (which does check FOV), assume we know roughly where he is
			if (IsVisible(m_enemy, false, &m_visibleEnemyParts))
			{
				m_isEnemyVisible = true;
				m_lastSawEnemyTimestamp = gpGlobals->time;
				m_lastEnemyPosition = CombatantCenter(m_enemy);
			}
			else
			{
				m_isEnemyVisible = false;
			}

			// check if enemy died
			if (IsCombatantAlive(m_enemy))
			{
				m_enemyDeathTimestamp = 0.0f;
				m_isLastEnemyDead = false;
			}
			else if (m_enemyDeathTimestamp == 0.0f)
			{
				// note time of death (to allow bots to overshoot for a time)
				m_enemyDeathTimestamp = gpGlobals->time;
				m_isLastEnemyDead = true;
			}
		}
	}
	else
	{
		m_isEnemyVisible = false;
	}

	// if we have seen an enemy recently, keep an eye on him if we can
	const float seenRecentTime = 3.0f;
	if (m_enemy.IsValid() && GetTimeSinceLastSawEnemy() < seenRecentTime)
		AimAtEnemy();
	else
		StopAiming();

	// hold, aim and release a charging weapon
	UpdateChargedFire();

	// Hack to fire while retreating
	// TODO: Encapsulate aiming and firing on enemies separately from current task
	if (GetDisposition() == IGNORE_ENEMIES)
		FireWeaponAtEnemy();

	// bots with low skill cannot switch weapons underwater
	if (GetProfile()->GetSkill() > 0.4f && pev->waterlevel == 3 && !IsActiveWeaponCanShootUnderwater())
		EquipBestWeapon(MUST_EQUIP);

	// don't wander around holding a grenade or a tool
	if (!IsAttacking() && (IsUsingGrenade() || (GetActiveWeapon() && GetActiveWeapon()->weaponClass == WEAPONCLASS_TOOL)))
		EquipBestWeapon();

	// check if our weapon is totally out of ammo
	if (IsActiveWeaponOutOfAmmo())
		EquipBestWeapon();

	// don't keep the melee weapon out if we have a gun with ammo
	if (IsUsingKnife() && !IsPrimaryWeaponEmpty())
		EquipBestWeapon();

	// if we haven't seen an enemy in awhile, and we switched to our pistol during combat,
	// switch back to our primary weapon (if it still has ammo left)
	const float safeRearmTime = 5.0f;
	if (!IsActiveWeaponReloading() && IsUsingPistol() && GetTimeSinceLastSawEnemy() > safeRearmTime)
		EquipBestWeapon();

	// reload our weapon if we must
	ReloadCheck();

	// make way
	const float avoidTime = 0.33f;
	if (gpGlobals->time - m_avoidTimestamp < avoidTime && m_avoid.IsValid())
		StrafeAwayFromPosition(&m_avoid->v.origin);
	else
		m_avoid = nullptr;

	if (m_isJumpCrouching)
	{
		const float duration = 0.75f;
		const float crouchDelayTime = 0.05f;
		const float standUpTime = 0.6f;
		float elapsed = gpGlobals->time - m_jumpCrouchTimestamp;

		if (elapsed > crouchDelayTime && elapsed < standUpTime)
			Crouch();

		if (elapsed >= standUpTime)
			StandUp();

		if (elapsed > duration)
			m_isJumpCrouching = false;
	}

	// if we're using a sniper rifle and are no longer attacking, stop looking thru scope
	if (!IsAtHidingSpot() && !IsAttacking() && IsUsingSniperRifle() && IsUsingScope())
		SecondaryAttack();

	// check encounter spots
	UpdatePeripheralVision();

	// watch for snipers
	if (CanSeeSniper() && !HasSeenSniperRecently())
	{
		const float sniperRecentInterval = 20.0f;
		m_sawEnemySniperTimer.Start(sniperRecentInterval);
	}

	// Follow nearby humans if our co-op is high and we have nothing else to do
	// If we were just following someone, don't auto-follow again for a short while to
	// give us a chance to do something else.
	const float minAutoFollowTeamwork = 0.4f;
	if (GetTeam() != 0
		&& GetProfile()->GetTeamwork() > minAutoFollowTeamwork
		&& CanAutoFollow()
		&& !IsBusy()
		&& !IsFollowing())
	{
		// chance of following is proportional to teamwork attribute
		if (GetProfile()->GetTeamwork() > RANDOM_FLOAT(0.0f, 1.0f))
		{
			edict_t *pLeader = GetClosestVisibleHumanFriend();
			if (pLeader)
			{
				// count how many bots are already following this player
				const int maxFollowCount = 2;
				if (GetBotFollowCount(pLeader) < maxFollowCount)
				{
					const float autoFollowRange = 300.0f;
					if ((pLeader->v.origin - pev->origin).IsLengthLessThan(autoFollowRange))
					{
						CNavArea *leaderArea = TheNavAreaGrid.GetNavArea(&pLeader->v.origin);
						if (leaderArea)
						{
							PathCost cost(this, FASTEST_ROUTE);
							float travelRange = NavAreaTravelDistance(GetLastKnownArea(), leaderArea, cost);
							if (travelRange >= 0.0f && travelRange < autoFollowRange)
							{
								// follow this human
								Follow(pLeader);
								PrintIfWatched("Auto-Following %s\n", STRING(pLeader->v.netname));
							}
						}
					}
				}
			}
		}
		else
		{
			// we decided not to follow, don't re-check for a duration
			m_allowAutoFollowTime = gpGlobals->time + 15.0f + (1.0f - GetProfile()->GetTeamwork()) * 30.0f;
		}
	}

	if (IsFollowing())
	{
		// if we are following someone, make sure they are still alive
		edict_t *pLeader = m_leader;
		if (!pLeader || !IsPlayerAlive(pLeader))
			StopFollowing();

		// decide whether to continue following them
		const float highTeamwork = 0.85f;
		if (IsFollowing() && GetProfile()->GetTeamwork() < highTeamwork)
		{
			float minFollowDuration = 15.0f;
			if (GetFollowDuration() > minFollowDuration + 40.0f * GetProfile()->GetTeamwork())
			{
				// we are bored of following our leader
				StopFollowing();
				PrintIfWatched("Stopping following - bored\n");
			}
		}
	}

	// Execute state machine
	if (m_isAttacking)
		m_attackState.OnUpdate(this);
	else
		m_state->OnUpdate(this);

	// don't move while reloading if an enemy may be around the corner, unless we see him.
	// with nobody seen for a while there's no reason to stop: keep hunting while reloading
	const float recentEnemyTime = 10.0f;
	if (IsActiveWeaponReloading() && !m_isEnemyVisible && GetTimeSinceLastSawEnemy() < recentEnemyTime)
	{
		ResetStuckMonitor();
		ClearMovement();
	}
}
