// tsugibot_scavenge.cpp - the Scavenge state: look for items lying around and
// collect them (weapons, ammo, batteries, health), and top up at wall chargers.
// Bots with little skill go by what they see, better ones remember where items
// are, and experts know the whole map's.
//
// Scavenging is never worth a fight: any enemy that triggers an attack takes
// the bot out of this state immediately (attacks are started from Update(),
// which switches state), and enemy noises send it to investigate.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"

#include <algorithm>

const float scavengeRange = 1200.0f;		// how far we notice items in sight
const float scavengeMinScore = 10.0f;		// below this (after distance falloff) an item isn't worth the trip
const float scavengeIgnoreTime = 30.0f;		// how long a target we failed to collect is skipped
const float scavengeNoPathTime = 10.0f;		// how long a target with no way to it from here is skipped
const int scavengeMaxPaths = 4;				// ways to plan in one search, at most
const float memorySkill = 0.3f;				// from this skill up, bots remember the items they've seen (NORMAL and HARD)...
const float wholeMapSkill = 0.9f;			// ...and from this one, they know the whole map's (EXPERT)
const float scavengeMaxDuration = 60.0f;	// give up scavenging after this long
const int scavengeMaxCollected = 8;			// go back to fighting after collecting this many
const int wellArmedPriority = 60;			// a usable weapon at least this good means we're armed (HL: the MP5 is 70, the 357 is 55)
const float batteryPriority = 1000.0f;		// extra worth of a battery to a perfectly skilled bot with no armor
const float chargerUseRange = 40.0f;		// distance from the charger's bounds where we can use it (player use radius is 64)

static const int MAX_HEALTH = 100;
static const int MAX_ARMOR = 100;
static const int WEAPON_SUIT_BIT = 31;

static bool HasSuit(const CTsugiBot *me)
{
	return (me->pev->weapons & (1u << WEAPON_SUIT_BIT)) != 0;
}

// How much of our armor is gone: 0 = none, 1 = all
static float ArmorNeed(const CTsugiBot *me)
{
	return Q_clamp((MAX_ARMOR - me->pev->armorvalue) / MAX_ARMOR, 0.0f, 1.0f);
}

// A better player goes to greater lengths for armor, but only when short of
// it: the pull drops with the square of what is missing, so with no armor a
// battery beats everything, and one that tops us up is no more than handy.
static float BatteryValue(const CTsugiBot *me)
{
	float need = ArmorNeed(me);
	if (need <= 0.0f)
		return 0.0f;

	return 20.0f + 80.0f * need + batteryPriority * me->GetProfile()->GetSkill() * need * need;
}

// Health is worth more the more we need it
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
		// with mp_weaponstay weapons never leave the floor, and the game hands
		// nothing to who already has them. Grenades and the like are exempt
		// (CHalfLifeMultiplay::CanHavePlayerItem).
		if (CVAR_GET_FLOAT("mp_weaponstay") > 0.0f && !(info->flags & WEAPONFLAG_LIMITINWORLD))
			return 0.0f;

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
float ScavengeState::GetValue(CTsugiBot *me, edict_t *pEntity)
{
	if (!pEntity || pEntity->free || (pEntity->v.flags & FL_KILLME))
		return 0.0f;

	const char *classname = STRING(pEntity->v.classname);
	if (!classname || !classname[0])
		return 0.0f;

	// wall chargers: hold "use" on them. An empty charger shows its "off" frame.
	if (!Q_strcmp(classname, "func_recharge"))
	{
		if (pEntity->v.frame != 0.0f || !HasSuit(me) || me->pev->armorvalue >= MAX_ARMOR)
			return 0.0f;

		return 20.0f + 70.0f * ArmorNeed(me);
	}

	if (!Q_strcmp(classname, "func_healthcharger"))
	{
		if (pEntity->v.frame != 0.0f || !HasSuit(me))
			return 0.0f;

		return HealthValue(me);
	}

	if (!IsItemAvailable(pEntity))
		return 0.0f;

	if (!Q_strcmp(classname, "item_battery"))
		return BatteryValue(me);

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

void ScavengeState::Ignore(const edict_t *pEntity, float duration)
{
	// replace the oldest entry
	int slot = 0;
	for (int i = 1; i < MAX_IGNORED; i++)
	{
		if (m_ignored[i].until < m_ignored[slot].until)
			slot = i;
	}

	m_ignored[slot].entity = pEntity;
	m_ignored[slot].until = gpGlobals->time + duration;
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
	// glass blocks: an item behind a window is usually somewhere else entirely
	UTIL_TraceLine(me->GetEyePosition(), pos, ignore_monsters, dont_ignore_glass, me->edict(), &result);

	return result.flFraction == 1.0f || result.pHit == pEntity;
}

ScavengeState::Knowledge ScavengeState::GetKnowledge(const CTsugiBot *me)
{
	float skill = me->GetProfile()->GetSkill();
	if (skill >= wholeMapSkill)
		return WHOLE_MAP;

	return (skill >= memorySkill) ? BY_MEMORY : BY_SIGHT;
}

bool ScavengeState::IsRemembered(int spot) const
{
	return m_rememberedGeneration == TheItems.GetGeneration() && spot >= 0 && spot < (int)m_remembered.size() && m_remembered[spot];
}

void ScavengeState::Remember(int spot)
{
	// another map, or another mesh: what we knew is gone
	if (m_rememberedGeneration != TheItems.GetGeneration())
	{
		m_rememberedGeneration = TheItems.GetGeneration();
		m_remembered.assign(TheItems.GetSpotCount(), false);
	}

	if (spot >= 0 && spot < (int)m_remembered.size())
		m_remembered[spot] = true;
}

// Whatever we're doing, take note of the items in front of us. Only the
// places of the map's own items are worth remembering: they come back.
void ScavengeState::UpdateMemory(CTsugiBot *me)
{
	if (!TheGameKind().scavenge || !m_memoryTimer.IsElapsed())
		return;

	m_memoryTimer.Start(0.5f);

	if (GetKnowledge(me) != BY_MEMORY)
		return;

	for (edict_t *pEntity : TheItems.GetItems())
	{
		if (pEntity->free || (!CItemManager::IsCharger(pEntity) && !IsItemAvailable(pEntity)))
			continue;

		Vector pos = UTIL_ComputeOrigin(pEntity);
		if ((pos - me->pev->origin).IsLengthGreaterThan(scavengeRange) || !me->InViewCone(&pos))
			continue;

		int spot = TheItems.GetSpot(pEntity);
		if (spot >= 0 && !IsRemembered(spot) && IsTargetVisible(me, pEntity))
			Remember(spot);
	}
}

// Plan the way to an item. Returns the distance, or -1 if there is no complete
// way there from where we are.
static float ComputeTravelDistance(CTsugiBot *me, const ItemAccess *access, bool *usesLift)
{
	*usesLift = false;

	CNavArea *startArea = me->GetLastKnownArea();
	if (!startArea)
		return -1.0f;

	PathCost cost(me, FASTEST_ROUTE);
	if (!NavAreaBuildPath(startArea, access->area, &access->pos, cost))
		return -1.0f;

	// from the item back to us, through the centers of the areas in between
	float distance = 0.0f;
	Vector pos = access->pos;
	for (CNavArea *area = access->area; area != startArea && area->GetParent(); area = area->GetParent())
	{
		if (area->GetParentHow() == GO_LIFT)
			*usesLift = true;

		if (area != access->area)
		{
			distance += (*area->GetCenter() - pos).Length();
			pos = *area->GetCenter();
		}
	}

	return distance + (me->pev->origin - pos).Length();
}

// Find the most worthwhile thing to collect, or nullptr. How far we look
// depends on our skill (see Knowledge), but we never go for what is out of
// reach, or has no way to it from here.
edict_t *ScavengeState::FindTarget(CTsugiBot *me, float minScore)
{
	// going into the state searches again right after the search that got us there
	if (m_foundTime == gpGlobals->time && m_found.IsValid())
		return m_found;

	m_found = nullptr;

	struct Candidate
	{
		edict_t *entity;
		const ItemAccess *access;
		int spot;
		float value;
		float score;		// if there was a straight way to it: the most it can be worth
	};
	std::vector<Candidate> candidates;

	const Knowledge knowledge = GetKnowledge(me);
	const float falloffRange = 600.0f;

	for (edict_t *pEntity : TheItems.GetItems())
	{
		if (IsIgnored(pEntity))
			continue;

		Candidate candidate;
		candidate.entity = pEntity;
		candidate.value = GetValue(me, pEntity);
		if (candidate.value <= 0.0f)
			continue;

		// closer is better
		float range = (UTIL_ComputeOrigin(pEntity) - me->pev->origin).Length();
		candidate.score = candidate.value / (1.0f + range / falloffRange);
		if (candidate.score <= minScore)
			continue;

		candidate.spot = TheItems.GetSpot(pEntity);
		bool isKnown = candidate.spot >= 0 && (knowledge == WHOLE_MAP || (knowledge == BY_MEMORY && IsRemembered(candidate.spot)));
		if (!isKnown && (range > scavengeRange || !IsTargetVisible(me, pEntity)))
			continue;

		candidate.access = TheItems.GetAccess(pEntity);
		if (!candidate.access)
			continue;

		candidates.push_back(candidate);
	}

	std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) { return a.score > b.score; });

	const Candidate *best = nullptr;
	float bestScore = minScore;
	int paths = 0;

	for (const Candidate &candidate : candidates)
	{
		// the real way is never shorter than the straight one: nothing from here on can win
		if (candidate.score <= bestScore || paths++ >= scavengeMaxPaths)
			break;

		bool usesLift;
		float distance = ComputeTravelDistance(me, candidate.access, &usesLift);
		if (distance < 0.0f)
		{
			me->PrintIfWatched("No way to %s from here\n", STRING(candidate.entity->v.classname));
			Ignore(candidate.entity, scavengeNoPathTime);
			continue;
		}

		// waiting for a lift costs as much as a long walk (see PathCost)
		const float liftPenalty = 400.0f;
		if (usesLift)
			distance += liftPenalty;

		float score = candidate.value / (1.0f + distance / falloffRange);
		if (score > bestScore)
		{
			const float liftTime = 20.0f;
			best = &candidate;
			bestScore = score;
			m_travelTime = distance / 150.0f + (usesLift ? liftTime : 0.0f);
		}
	}

	if (!best)
		return nullptr;

	if (knowledge == BY_MEMORY)
		Remember(best->spot);

	m_found = best->entity;
	m_foundTime = gpGlobals->time;
	return best->entity;
}

// Distance from our origin to the entity's bounding box (what the engine's use search measures)
static float RangeToBounds(const CTsugiBot *me, const edict_t *pEntity)
{
	Vector closest;
	for (int i = 0; i < 3; i++)
		closest[i] = Q_max<float>(pEntity->v.absmin[i], Q_min<float>(me->pev->origin[i], pEntity->v.absmax[i]));

	return (closest - me->pev->origin).Length();
}

bool ScavengeState::SelectTarget(CTsugiBot *me)
{
	me->DestroyPath();
	m_target = nullptr;

	edict_t *pTarget = FindTarget(me, scavengeMinScore);
	m_found = nullptr;
	if (!pTarget)
		return false;

	const ItemAccess *access = TheItems.GetAccess(pTarget);
	if (!access)
		return false;

	m_target = pTarget;
	m_isCharger = CItemManager::IsCharger(pTarget);
	m_targetPos = UTIL_ComputeOrigin(pTarget);
	m_goalPos = access->pos;
	m_isCharging = false;
	m_targetTimer.Start(5.0f + m_travelTime);

	me->PrintIfWatched("Scavenging %s\n", STRING(pTarget->v.classname));

	// if we may not plan a path yet, the update does it as soon as we can
	if (!me->ComputePath(access->area, &m_goalPos, FASTEST_ROUTE))
		me->DestroyPath();

	return true;
}

void ScavengeState::GiveUpTarget(CTsugiBot *me)
{
	me->PrintIfWatched("Can't collect %s, skipping it\n", m_target.IsValid() ? STRING(m_target->v.classname) : "item");
	Ignore(m_target, scavengeIgnoreTime);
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
	if (!m_target.IsValid() || GetValue(me, m_target) <= 0.0f)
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

		// the mesh ends a little short of the wall: take the last steps without it
		const float atGoalRange = 32.0f;
		if ((m_goalPos - me->pev->origin).Make2D().IsLengthLessThan(atGoalRange))
		{
			me->DestroyPath();
			me->MoveTowardsPosition(&m_targetPos);
			return;
		}
	}
	else
	{
		// right on top of it: step onto it to pick it up
		Vector to = m_targetPos - me->pev->origin;
		const float touchRange = 64.0f;
		const ItemAccess *access = TheItems.GetAccess(m_target);
		float height = m_targetPos.z - me->GetFeetZ();

		// one up on a crate or a ledge: from the right place, jump for it
		bool isWithinJump = access && access->area == me->GetLastKnownArea() && height > 0.0f && height <= JumpCrouchHeight;

		if (to.Make2D().IsLengthLessThan(touchRange) && (Q_abs(height) < HalfHumanHeight || isWithinJump))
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

		// all the way there, or not at all: a path may also end near its goal
		const ItemAccess *access = TheItems.GetAccess(m_target);
		if (!access || !me->ComputePath(access->area, &m_goalPos, FASTEST_ROUTE) || me->GetPathEndArea() != access->area)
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
