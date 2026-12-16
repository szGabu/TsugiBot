// tsugibot_scavenge.cpp - the Scavenge state: look for items lying around and
// collect them (weapons, ammo, batteries, health), and top up at wall chargers.
//
// Scavenging is never worth a fight: any enemy that triggers an attack takes
// the bot out of this state immediately (attacks are started from Update(),
// which switches state), and enemy noises send it to investigate.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

const float scavengeRange = 2000.0f;		// how far we look for items
const float scavengeVisibleRange = 1200.0f;	// items we can see this close come before anything out of sight
const float scavengeRecheckInterval = 1.0f;	// how often we look for a visible item while heading to one out of sight
const float scavengeMinScore = 10.0f;		// below this (after distance falloff) an item isn't worth the trip
const float scavengeIgnoreTime = 30.0f;		// how long a target we failed to collect is skipped
const float scavengeMaxDuration = 60.0f;	// give up scavenging after this long
const int scavengeMaxCollected = 8;			// go back to fighting after collecting this many
const int wellArmedPriority = 60;			// a usable weapon at least this good means we're armed (HL: the MP5 is 70, the 357 is 55)
const float batteryPriority = 1000.0f;		// batteries always come before anything else in range
const float chargerUseRange = 40.0f;		// distance from the charger's bounds where we can use it (player use radius is 64)

static const int MAX_HEALTH = 100;
static const int MAX_ARMOR = 100;
static const int WEAPON_SUIT_BIT = 31;

static bool HasSuit(const CTsugiBot *me)
{
	return (me->pev->weapons & (1u << WEAPON_SUIT_BIT)) != 0;
}

// Health is worth more the more we need it, but never as much as a battery
static float HealthValue(const CTsugiBot *me)
{
	if (me->pev->health >= MAX_HEALTH)
		return 0.0f;

	return 40.0f + 0.4f * (MAX_HEALTH - me->pev->health);
}

// Is this a weapon we'd actually fight with?
static bool IsCombatWeapon(const BotWeaponInfo *info)
{
	switch (info->weaponClass)
	{
	case WEAPONCLASS_PISTOL:
	case WEAPONCLASS_SHOTGUN:
	case WEAPONCLASS_AUTOMATIC:
	case WEAPONCLASS_SNIPER:
	case WEAPONCLASS_EXPLOSIVE:
		return true;
	default:
		return false;
	}
}

// Priority of the best combat weapon we own and can fire, 0 if none
int GetBestArmedPriority(const CTsugiBot *me)
{
	int best = 0;
	for (int id = 1; id < 32; id++)
	{
		if (!BotWeaponDatabase::HasWeapon(me->edict(), id))
			continue;

		const BotWeaponInfo *info = TheBotWeapons.GetInfo(id);
		if (!info || !IsCombatWeapon(info) || !me->HasWeaponAmmo(info))
			continue;

		best = Q_max(best, info->priority);
	}

	return best;
}

bool IsPoorlyArmed(const CTsugiBot *me)
{
	return GetBestArmedPriority(me) < wellArmedPriority;
}

// How much we need ammo for this weapon: 0 = full, 1 = empty
static float AmmoNeed(const CTsugiBot *me, const BotWeaponInfo *info)
{
	if (!info || info->ammo1 < 0 || info->maxAmmo1 <= 0)
		return 0.0f;

	int total = TheBotWeapons.GetTotalAmmo(me->entindex(), info);
	if (total < 0)
		return 0.0f;

	return 1.0f - Q_min(1.0f, float(total) / float(info->maxAmmo1));
}

// Which weapons each stock (HL and Opposing Force) ammo item feeds
struct AmmoFeeds
{
	const char *ammo;
	const char *weapons[3];
};

static const AmmoFeeds s_ammoFeeds[] =
{
	{ "ammo_9mmclip",		{ "weapon_9mmhandgun", "weapon_glock", "weapon_9mmAR" } },
	{ "ammo_glockclip",		{ "weapon_9mmhandgun", "weapon_glock", "weapon_9mmAR" } },
	{ "ammo_9mmAR",			{ "weapon_9mmAR", "weapon_mp5", "weapon_9mmhandgun" } },
	{ "ammo_mp5clip",		{ "weapon_9mmAR", "weapon_mp5", "weapon_9mmhandgun" } },
	{ "ammo_9mmbox",		{ "weapon_9mmAR", "weapon_mp5", "weapon_9mmhandgun" } },
	{ "ammo_ARgrenades",	{ "weapon_9mmAR", "weapon_mp5" } },
	{ "ammo_mp5grenades",	{ "weapon_9mmAR", "weapon_mp5" } },
	{ "ammo_buckshot",		{ "weapon_shotgun" } },
	{ "ammo_357",			{ "weapon_357", "weapon_python", "weapon_eagle" } },
	{ "ammo_crossbow",		{ "weapon_crossbow" } },
	{ "ammo_gaussclip",		{ "weapon_gauss", "weapon_egon" } },
	{ "ammo_egonclip",		{ "weapon_gauss", "weapon_egon" } },
	{ "ammo_rpgclip",		{ "weapon_rpg" } },
	{ "ammo_556",			{ "weapon_m249" } },
	{ "ammo_762",			{ "weapon_sniperrifle" } },
	{ "ammo_spore",			{ "weapon_sporelauncher" } },
};

// Value of an ammo item: high when a gun we own is running dry
static float AmmoValue(const CTsugiBot *me, const char *classname)
{
	float need = 0.0f;
	bool known = false;
	bool feedsOwned = false;

	for (size_t i = 0; i < ARRAYSIZE(s_ammoFeeds); i++)
	{
		if (Q_stricmp(classname, s_ammoFeeds[i].ammo))
			continue;

		known = true;
		for (const char *weapon : s_ammoFeeds[i].weapons)
		{
			if (!weapon)
				break;

			const BotWeaponInfo *info = TheBotWeapons.GetInfo(weapon);
			if (!info || !BotWeaponDatabase::HasWeapon(me->edict(), info->id))
				continue;

			feedsOwned = true;
			need = Q_max(need, AmmoNeed(me, info));
		}
		break;
	}

	if (!known)
	{
		// some other mod's ammo: go by our neediest gun
		for (int id = 1; id < 32; id++)
		{
			const BotWeaponInfo *info = TheBotWeapons.GetInfo(id);
			if (!info || !IsCombatWeapon(info) || !BotWeaponDatabase::HasWeapon(me->edict(), id))
				continue;

			feedsOwned = true;
			need = Q_max(need, AmmoNeed(me, info));
		}
	}

	// ammo for guns we don't have is barely worth it
	if (!feedsOwned)
		return 5.0f;

	if (need <= 0.0f)
		return 0.0f;

	return 10.0f + 60.0f * need;
}

// Value of a weapon lying around: an upgrade over what we fight with is worth a lot
static float WeaponValue(const CTsugiBot *me, const char *classname)
{
	const BotWeaponInfo *info = TheBotWeapons.GetInfo(classname);
	if (!info)
		return 50.0f;	// not in the weapon list, but probably useful

	// a weapon we already own only gives its ammo
	if (BotWeaponDatabase::HasWeapon(me->edict(), info->id))
	{
		float need = AmmoNeed(me, info);
		return need > 0.0f ? 10.0f + 50.0f * need : 0.0f;
	}

	if (!IsCombatWeapon(info))
		return 15.0f;

	int upgrade = info->priority - GetBestArmedPriority(me);
	if (upgrade <= 0)
		return 25.0f;	// a backup weapon

	return 40.0f + 1.5f * upgrade;
}

static bool IsItemAvailable(const edict_t *pEntity)
{
	// picked up items are hidden until they respawn, carried weapons have an owner
	if (pEntity->v.effects & EF_NODRAW)
		return false;

	if (pEntity->v.owner)
		return false;

	return pEntity->v.solid == SOLID_TRIGGER;
}

// How much we want this entity right now, ignoring distance. 0 = not at all.
float ScavengeState::GetValue(CTsugiBot *me, edict_t *pEntity, bool *isCharger)
{
	*isCharger = false;

	if (!pEntity || pEntity->free || (pEntity->v.flags & FL_KILLME))
		return 0.0f;

	const char *classname = STRING(pEntity->v.classname);
	if (!classname || !classname[0])
		return 0.0f;

	// wall chargers: hold "use" on them. An empty charger shows its "off" frame.
	if (!Q_strcmp(classname, "func_recharge"))
	{
		*isCharger = true;
		if (pEntity->v.frame != 0.0f || !HasSuit(me) || me->pev->armorvalue >= MAX_ARMOR)
			return 0.0f;

		return 90.0f;
	}

	if (!Q_strcmp(classname, "func_healthcharger"))
	{
		*isCharger = true;
		if (pEntity->v.frame != 0.0f || !HasSuit(me))
			return 0.0f;

		return HealthValue(me);
	}

	if (!IsItemAvailable(pEntity))
		return 0.0f;

	// batteries come first (see batteryPriority)
	if (!Q_strcmp(classname, "item_battery"))
		return (me->pev->armorvalue < MAX_ARMOR) ? 100.0f : 0.0f;

	if (!Q_strcmp(classname, "item_healthkit"))
		return HealthValue(me);

	// dropped by a dead player: guns and ammo
	if (!Q_strcmp(classname, "weaponbox"))
		return IsPoorlyArmed(me) ? 80.0f : 50.0f;

	if (!Q_strncmp(classname, "weapon_", 7))
		return WeaponValue(me, classname);

	if (!Q_strncmp(classname, "ammo_", 5))
		return AmmoValue(me, classname);

	if (!Q_strcmp(classname, "item_longjump"))
	{
		const char *slj = g_engfuncs.pfnGetPhysicsKeyValue ? g_engfuncs.pfnGetPhysicsKeyValue(me->edict(), "slj") : nullptr;
		if (slj && slj[0] == '1')
			return 0.0f;

		return 40.0f;
	}

	return 0.0f;
}

bool ScavengeState::IsIgnored(const edict_t *pEntity) const
{
	for (int i = 0; i < MAX_IGNORED; i++)
	{
		if (m_ignored[i].entity == pEntity && gpGlobals->time < m_ignored[i].until)
			return true;
	}

	return false;
}

void ScavengeState::Ignore(const edict_t *pEntity)
{
	// replace the oldest entry
	int slot = 0;
	for (int i = 1; i < MAX_IGNORED; i++)
	{
		if (m_ignored[i].until < m_ignored[slot].until)
			slot = i;
	}

	m_ignored[slot].entity = pEntity;
	m_ignored[slot].until = gpGlobals->time + scavengeIgnoreTime;
}

// Can we see this item (or charger) from where we stand?
static bool IsTargetVisible(const CTsugiBot *me, edict_t *pEntity)
{
	// items lie on the floor: aim a little above their origin.
	// Chargers are brushes in a wall: the trace ends on the charger itself.
	Vector pos = UTIL_ComputeOrigin(pEntity);
	if (pEntity->v.solid != SOLID_BSP)
		pos.z += 8.0f;

	TraceResult result;
	UTIL_TraceLine(me->GetEyePosition(), pos, ignore_monsters, ignore_glass, me->edict(), &result);

	return result.flFraction == 1.0f || result.pHit == pEntity;
}

// Find the most worthwhile thing to collect, or nullptr.
// Things we can see nearby come first; only when there are none do we go after
// one out of sight (we know where it is, we just have to go and look).
// If 'visibleOnly' is set, out of sight things are never returned.
edict_t *ScavengeState::FindTarget(CTsugiBot *me, float minScore, bool visibleOnly)
{
	edict_t *bestVisible = nullptr;
	float bestVisibleScore = minScore;
	edict_t *bestHidden = nullptr;
	float bestHiddenScore = minScore;

	edict_t *pEntity = nullptr;
	while (!FNullEnt(pEntity = FIND_ENTITY_IN_SPHERE(pEntity, me->pev->origin, scavengeRange)))
	{
		if (IsIgnored(pEntity))
			continue;

		bool isCharger;
		float value = GetValue(me, pEntity, &isCharger);
		if (value <= 0.0f)
			continue;

		// closer is better
		float range = (UTIL_ComputeOrigin(pEntity) - me->pev->origin).Length();
		float score = value / (1.0f + range / 600.0f);

		if (!Q_strcmp(STRING(pEntity->v.classname), "item_battery"))
			score += batteryPriority;

		if (range < scavengeVisibleRange && IsTargetVisible(me, pEntity))
		{
			if (score > bestVisibleScore)
			{
				bestVisibleScore = score;
				bestVisible = pEntity;
			}
		}
		else if (!visibleOnly && score > bestHiddenScore)
		{
			bestHiddenScore = score;
			bestHidden = pEntity;
		}
	}

	return bestVisible ? bestVisible : bestHidden;
}

// Distance from our origin to the entity's bounding box (what the engine's use search measures)
static float RangeToBounds(const CTsugiBot *me, const edict_t *pEntity)
{
	Vector closest;
	for (int i = 0; i < 3; i++)
		closest[i] = Q_max<float>(pEntity->v.absmin[i], Q_min<float>(me->pev->origin[i], pEntity->v.absmax[i]));

	return (closest - me->pev->origin).Length();
}

bool ScavengeState::SelectTarget(CTsugiBot *me, edict_t *pTarget)
{
	me->DestroyPath();
	m_target = nullptr;

	if (!pTarget)
		pTarget = FindTarget(me, scavengeMinScore);

	if (!pTarget)
		return false;

	m_recheckTimer.Start(scavengeRecheckInterval);

	bool isCharger;
	GetValue(me, pTarget, &isCharger);

	m_target = pTarget;
	m_isCharger = isCharger;
	m_targetPos = UTIL_ComputeOrigin(pTarget);
	m_isCharging = false;

	// a charger sits in a wall: walk to the closest point of the nav mesh
	CNavArea *goalArea = TheNavAreaGrid.GetNearestNavArea(&m_targetPos);
	m_goalPos = m_targetPos;
	if (goalArea && m_isCharger)
		goalArea->GetClosestPointOnArea(&m_targetPos, &m_goalPos);

	float range = (m_targetPos - me->pev->origin).Length();
	m_targetTimer.Start(5.0f + range / 150.0f);

	me->PrintIfWatched("Scavenging %s\n", STRING(pTarget->v.classname));

	if (!goalArea || !me->ComputePath(goalArea, &m_goalPos, FASTEST_ROUTE))
	{
		// let the update decide if it's close enough to walk straight to it
		me->DestroyPath();
	}

	return true;
}

void ScavengeState::GiveUpTarget(CTsugiBot *me)
{
	me->PrintIfWatched("Can't collect %s, skipping it\n", m_target.IsValid() ? STRING(m_target->v.classname) : "item");
	Ignore(m_target);
	m_target = nullptr;
}

void ScavengeState::OnEnter(CTsugiBot *me)
{
	me->Run();
	me->StandUp();
	me->SetDisposition(CTsugiBot::ENGAGE_AND_INVESTIGATE);
	me->SetTask(CTsugiBot::SCAVENGE);
	me->DestroyPath();

	m_collected = 0;
	m_target = nullptr;
	m_isCharging = false;

	SelectTarget(me);
}

void ScavengeState::OnUpdate(CTsugiBot *me)
{
	// enemy noises: go look (seeing an enemy starts an attack on its own)
	if (me->ShouldInvestigateNoise())
	{
		me->InvestigateNoise();
		return;
	}

	if (gpGlobals->time - me->GetStateTimestamp() > scavengeMaxDuration || m_collected >= scavengeMaxCollected)
	{
		me->PrintIfWatched("Done scavenging\n");
		me->StopScavenging(false);
		return;
	}

	// our target was taken (by us or someone else), or we don't need it any more
	bool isCharger;
	if (!m_target.IsValid() || GetValue(me, m_target, &isCharger) <= 0.0f)
	{
		if (m_target.IsValid())
			m_collected++;

		if (!SelectTarget(me))
		{
			me->PrintIfWatched("Nothing left to scavenge\n");
			me->StopScavenging(true);
		}
		return;
	}

	if (m_targetTimer.IsElapsed())
	{
		GiveUpTarget(me);
		return;
	}

	// heading for something out of sight: switch to anything worthwhile we see on the way
	if (m_recheckTimer.IsElapsed() && !m_isCharging)
	{
		m_recheckTimer.Start(scavengeRecheckInterval);

		if (!IsTargetVisible(me, m_target))
		{
			edict_t *pSeen = FindTarget(me, scavengeMinScore, true);
			if (pSeen && pSeen != m_target)
			{
				me->PrintIfWatched("Spotted %s, going for it instead\n", STRING(pSeen->v.classname));
				SelectTarget(me, pSeen);
				return;
			}
		}
	}

	if (m_isCharger)
	{
		if (RangeToBounds(me, m_target) < chargerUseRange)
		{
			me->SetLookAt("Wall charger", &m_targetPos, PRIORITY_HIGH);

			// hold "use" while looking at it
			if (me->IsLookingAtPosition(&m_targetPos))
			{
				me->UseEnvironment();

				// charging must make progress, or the charger isn't working for us
				float charge = me->pev->health + me->pev->armorvalue;
				if (!m_isCharging || charge > m_lastCharge)
				{
					m_isCharging = true;
					m_lastCharge = charge;
					m_chargeTimer.Start(2.0f);
					m_targetTimer.Start(5.0f);
				}
				else if (m_chargeTimer.IsElapsed())
				{
					GiveUpTarget(me);
				}
			}
			return;
		}
	}
	else
	{
		// right on top of it: step onto it to pick it up
		Vector to = m_targetPos - me->pev->origin;
		const float touchRange = 64.0f;
		if (to.Make2D().IsLengthLessThan(touchRange) && Q_abs(m_targetPos.z - me->GetFeetZ()) < HalfHumanHeight)
		{
			me->DestroyPath();
			me->MoveTowardsPosition(&m_targetPos);
			return;
		}
	}

	me->UpdateLookAround();

	if (!me->HasPath())
	{
		if (!me->IsRepathAllowed())
			return;

		CNavArea *goalArea = TheNavAreaGrid.GetNearestNavArea(&m_goalPos);
		if (!goalArea || !me->ComputePath(goalArea, &m_goalPos, FASTEST_ROUTE))
		{
			GiveUpTarget(me);
			return;
		}
	}

	if (me->UpdatePathMovement() == CTsugiBot::PATH_FAILURE)
		me->DestroyPath();
}

void ScavengeState::OnExit(CTsugiBot *me)
{
	me->DestroyPath();
	me->ClearLookAt();
	me->ResetStuckMonitor();
	m_isCharging = false;
}
