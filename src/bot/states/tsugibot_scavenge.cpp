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
const float scavengeMinScore = 10.0f;		// below this (after distance falloff) an item isn't worth the trip
const float scavengeIgnoreTime = 30.0f;		// how long a target we failed to collect is skipped
const float scavengeMaxDuration = 45.0f;	// give up scavenging after this long
const int scavengeMaxCollected = 5;			// go back to fighting after collecting this many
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

	if (!Q_strcmp(classname, "weaponbox"))
		return 50.0f;

	if (!Q_strncmp(classname, "weapon_", 7))
	{
		// a weapon we already own only gives ammo
		const BotWeaponInfo *info = TheBotWeapons.GetInfo(classname);
		if (info && BotWeaponDatabase::HasWeapon(me->edict(), info->id))
			return 15.0f;

		return 70.0f;
	}

	if (!Q_strncmp(classname, "ammo_", 5))
		return 15.0f;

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

// Find the most worthwhile thing to collect, or nullptr
edict_t *ScavengeState::FindTarget(CTsugiBot *me, float minScore)
{
	edict_t *best = nullptr;
	float bestScore = minScore;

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

		if (score > bestScore)
		{
			bestScore = score;
			best = pEntity;
		}
	}

	return best;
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
	if (!pTarget)
		return false;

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
