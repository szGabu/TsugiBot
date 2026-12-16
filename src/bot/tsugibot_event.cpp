// tsugibot_event.cpp - how a bot reacts to game events.
// Ported from ReGameDLL_CS dlls/bot/cs_bot_event.cpp (minus bomb, hostage,
// round and radio handling).

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"
#include "bot/monster_awareness.h"

void CTsugiBot::OnEvent(GameEventType event, edict_t *pEntity, edict_t *pOther)
{
	if (!IsAlive())
		return;

	edict_t *pPlayer = (pEntity && (pEntity->v.flags & (FL_CLIENT | FL_FAKECLIENT))) ? pEntity : nullptr;

	// If we just saw a nearby friend die, and we haven't yet acquired an enemy
	// automatically acquire our dead friend's killer
	if (!IsAttacking() && (GetDisposition() == ENGAGE_AND_INVESTIGATE || GetDisposition() == OPPORTUNITY_FIRE))
	{
		if (event == EVENT_PLAYER_DIED && pPlayer && pPlayer != edict())
		{
			edict_t *pVictim = pPlayer;
			if (BotRelationship(pVictim) == BOT_TEAMMATE)
			{
				edict_t *pKiller = pOther;

				// check that attacker is an enemy (for friendly fire, etc)
				if (pKiller && IsEnemy(pKiller))
				{
					// check if we saw our friend die - dont check FOV - assume we're aware of our surroundings in combat
					// snipers stay put
					if (!IsSniper() && IsVisible(&pVictim->v.origin))
					{
						// people are dying - we should hurry
						Hurry(RANDOM_FLOAT(10.0f, 15.0f));

						// if we're hiding with only our knife, be a little more cautious
						const float knifeAmbushChance = 50.0f;
						if (!IsHiding() || !IsUsingKnife() || RANDOM_FLOAT(0, 100) < knifeAmbushChance)
						{
							PrintIfWatched("Attacking our friend's killer!\n");
							Attack(pKiller);
							return;
						}
					}
				}
			}
		}
	}

	switch (event)
	{
	case EVENT_PLAYER_DIED:
	{
		if (!pPlayer)
			return;

		edict_t *pVictim = pPlayer;
		edict_t *pKiller = (pOther && (pOther->v.flags & (FL_CLIENT | FL_FAKECLIENT))) ? pOther : nullptr;

		// keep track of the last player we killed
		if (pKiller == edict())
		{
			m_lastVictimID = ENTINDEX(pVictim);

			// a kill lifts the spirits
			IncreaseMorale();
		}

		if (pVictim == edict())
			return;

		// react to teammate death (team games only)
		if (GetTeam() != 0 && BotRelationship(pVictim) == BOT_TEAMMATE)
		{
			if (IsHunting())
			{
				PrintIfWatched("Rethinking hunt due to teammate death\n");
				Idle();
				return;
			}

			if (IsAttacking())
			{
				if (GetTimeSinceLastSawEnemy() > 0.4f)
				{
					PrintIfWatched("Rethinking my attack due to teammate death\n");

					// allow us to sneak past windows, doors, etc
					IgnoreEnemies(1.0f);

					// move to last known position of enemy - this could cause us to flank if
					// the danger has changed due to our teammate's recent death
					SetTask(MOVE_TO_LAST_KNOWN_ENEMY_POSITION, GetEnemy());
					MoveTo(&GetLastKnownEnemyPosition());
					return;
				}
			}
		}

		return;
	}
	case EVENT_WEAPON_FIRED:
	case EVENT_WEAPON_FIRED_ON_EMPTY:
	case EVENT_WEAPON_RELOADED:
	{
		if (m_enemy == pEntity && IsUsingKnife())
			ForceRun(5.0f);

		break;
	}
	default:
		break;
	}

	// only players and monsters make noises we care about (doors and breakables have no owner)
	if (!pPlayer)
	{
		if (!IsMonsterAlive(pEntity))
			return;

		pPlayer = pEntity;
	}

	// don't pay attention to noise that friends make
	if (!IsEnemy(pPlayer))
		return;

	float range;
	PriorityType priority;
	bool isHostile;
	if (IsGameEventAudible(event, pEntity, pOther, &range, &priority, &isHostile) == false)
		return;

	// check if noise is close enough for us to hear
	// explosions happen where the projectile is, not where its owner stands
	const Vector *newNoisePosition = &pPlayer->v.origin;
	if (event == EVENT_HE_GRENADE_EXPLODED && pOther)
		newNoisePosition = &pOther->v.origin;

	float newNoiseDist = (pev->origin - *newNoisePosition).Length();
	if (newNoiseDist < range)
	{
		// we heard the sound
		if ((IsLocalPlayerWatchingMe() && cv_bot_debug.value == 3.0f) || cv_bot_debug.value == 4.0f)
		{
			PrintIfWatched("Heard noise (%s from %s, pri %s, time %3.1f)\n",
				(event == EVENT_WEAPON_FIRED) ? "Weapon fire " : "",
				STRING(pPlayer->v.netname),
				(priority == PRIORITY_HIGH) ? "HIGH" : ((priority == PRIORITY_MEDIUM) ? "MEDIUM" : "LOW"),
				gpGlobals->time);
		}

		if (event == EVENT_PLAYER_FOOTSTEP && IsUsingSniperRifle() && newNoiseDist < 300.0f)
			EquipPistol();

		// should we pay attention to it
		// if noise timestamp is zero, there is no prior noise
		if (m_noiseTimestamp > 0.0f)
		{
			// only overwrite recent sound if we are louder (closer), or more important - if old noise was long ago, its faded
			const float shortTermMemoryTime = 3.0f;
			if (gpGlobals->time - m_noiseTimestamp < shortTermMemoryTime)
			{
				// prior noise is more important - ignore new one
				if (priority < m_noisePriority)
					return;

				float oldNoiseDist = (pev->origin - m_noisePosition).Length();
				if (newNoiseDist >= oldNoiseDist)
					return;
			}
		}

		// find the area in which the noise occured
		// TODO: Better handle when noise occurs off the nav mesh
		// TODO: Make sure noise area is not through a wall or ceiling from source of noise
		// TODO: Change GetNavTravelTime to better deal with NULL destination areas
		CNavArea *noiseArea = TheNavAreaGrid.GetNavArea(newNoisePosition);
		if (!noiseArea)
			noiseArea = TheNavAreaGrid.GetNearestNavArea(newNoisePosition);

		if (!noiseArea)
		{
			PrintIfWatched("  *** Noise occurred off the nav mesh - ignoring!\n");
			return;
		}

		m_noiseArea = noiseArea;

		// remember noise priority
		m_noisePriority = priority;

		// randomize noise position in the area a bit - hearing isn't very accurate
		// the closer the noise is, the more accurate our placement
		// TODO: Make sure not to pick a position on the opposite side of ourselves.
		const float maxErrorRadius = 400.0f;
		const float maxHearingRange = 2000.0f;
		float errorRadius = maxErrorRadius * newNoiseDist / maxHearingRange;

		m_noisePosition.x = newNoisePosition->x + RANDOM_FLOAT(-errorRadius, errorRadius);
		m_noisePosition.y = newNoisePosition->y + RANDOM_FLOAT(-errorRadius, errorRadius);

		// make sure noise position remains in the same area
		m_noiseArea->GetClosestPointOnArea(&m_noisePosition, &m_noisePosition);

		m_isNoiseTravelRangeChecked = false;

		// note when we heard the noise
		m_noiseTimestamp = gpGlobals->time;
	}
}

// Determine if this event is audible, and if so, return its audible range and priority
bool IsGameEventAudible(GameEventType event, edict_t *pEntity, edict_t *pOther, float *range, PriorityType *priority, bool *isHostile)
{
	const float ShortRange = 1000.0f;
	const float NormalRange = 2000.0f;

	switch (event)
	{
	case EVENT_WEAPON_FIRED:
	{
		if (!pEntity)
			return false;

		// melee weapons are quiet
		const BotWeaponState *ws = TheBotWeapons.GetState(ENTINDEX(pEntity));
		const BotWeaponInfo *info = ws ? TheBotWeapons.GetInfo(ws->activeId) : nullptr;

		if (info && info->weaponClass == WEAPONCLASS_MELEE)
			*range = ShortRange;
		else if (info && info->weaponClass == WEAPONCLASS_TRAP)
			return false;
		else
			*range = NormalRange;

		*priority = PRIORITY_HIGH;
		*isHostile = true;
		return true;
	}
	case EVENT_MONSTER_FIRED:
		*range = NormalRange;
		*priority = PRIORITY_HIGH;
		*isHostile = true;
		return true;

	case EVENT_MONSTER_NOISE:
		*range = 1100.0f;
		*priority = PRIORITY_MEDIUM;
		*isHostile = true;
		return true;

	case EVENT_HE_GRENADE_EXPLODED:
		*range = 99999.0f;
		*priority = PRIORITY_HIGH;
		*isHostile = true;
		return true;

	case EVENT_GRENADE_BOUNCED:
		*range = 500.0f;
		*priority = PRIORITY_LOW;
		*isHostile = true;
		return true;

	case EVENT_BREAK_GLASS:
	case EVENT_BREAK_WOOD:
	case EVENT_BREAK_METAL:
	case EVENT_BREAK_FLESH:
	case EVENT_BREAK_CONCRETE:
		*range = 1100.0f;
		*priority = PRIORITY_MEDIUM;
		*isHostile = true;
		return true;

	case EVENT_DOOR:
		*range = 1100.0f;
		*priority = PRIORITY_MEDIUM;
		*isHostile = false;
		return true;

	case EVENT_WEAPON_FIRED_ON_EMPTY:
	case EVENT_PLAYER_FOOTSTEP:
	case EVENT_WEAPON_RELOADED:
	case EVENT_WEAPON_ZOOMED:
	case EVENT_PLAYER_LANDED_FROM_HEIGHT:
		*range = 1100.0f;
		*priority = PRIORITY_LOW;
		*isHostile = false;
		return true;

	default:
		break;
	}

	return false;
}

const char *GameEventName[NUM_GAME_EVENTS + 1] =
{
	"EVENT_INVALID",
	"EVENT_WEAPON_FIRED",
	"EVENT_WEAPON_FIRED_ON_EMPTY",
	"EVENT_WEAPON_RELOADED",
	"EVENT_HE_GRENADE_EXPLODED",
	"EVENT_GRENADE_BOUNCED",
	"EVENT_BEING_SHOT_AT",
	"EVENT_PLAYER_FOOTSTEP",
	"EVENT_PLAYER_JUMPED",
	"EVENT_PLAYER_DIED",
	"EVENT_PLAYER_LANDED_FROM_HEIGHT",
	"EVENT_PLAYER_TOOK_DAMAGE",
	"EVENT_DOOR",
	"EVENT_BREAK_GLASS",
	"EVENT_BREAK_WOOD",
	"EVENT_BREAK_METAL",
	"EVENT_BREAK_FLESH",
	"EVENT_BREAK_CONCRETE",
	"EVENT_PLAYER_SPAWNED",
	"EVENT_WEAPON_ZOOMED",
	"EVENT_MONSTER_FIRED",
	"EVENT_MONSTER_NOISE",
	nullptr,
};
