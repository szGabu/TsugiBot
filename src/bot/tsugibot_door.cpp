// tsugibot_door.cpp - sorting the map's doors and blocking the nav links
// through the ones that never open. See tsugibot_door.h.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"

CDoorManager TheDoors;

// func_door spawnflags (dlls/doors.h)
static const int SF_DOOR_START_OPEN_FLAG = 1;
static const int SF_DOOR_USE_ONLY_FLAG = 256;

// how far around a door's box a crossing still counts as going through it
static const float DoorPad = 4.0f;

// how far a door may move or turn before we call it open
static const float DoorMovedDistance = 1.0f;
static const float DoorMovedAngle = 1.0f;

// how often sealed doors are checked for having moved
static const float DoorCheckInterval = 3.0f;

bool NavDoor_IsLinkBlocked(const CNavArea *from, const CNavArea *to)
{
	return TheDoors.IsLinkBlocked(from, to);
}

bool NavDoor_IsSealedOff(const CNavArea *area)
{
	return TheDoors.IsSealedOff(area);
}

void NavDoor_OnAreaDestroyed(const CNavArea *area)
{
	if (area)
		TheDoors.OnAreaDestroyed(area);
	else
		TheDoors.Clear();
}

// ---------------------------------------------------------------------------
// CDoor
// ---------------------------------------------------------------------------
const char *CDoor::KindName(Kind kind)
{
	switch (kind)
	{
	case SEALED:		return "sealed";
	case TOUCH:			return "opens on touch";
	case USE_ONLY:		return "use only";
	case BUTTON:		return "button";
	case TRIGGERED:		return "triggered";
	case DAMAGEABLE:	return "damageable";
	case STARTS_OPEN:	return "starts open";
	default:			return "?";
	}
}

bool CDoor::HasMoved() const
{
	if (!m_entity || m_entity->free || m_entity->serialnumber != m_serialNumber)
		return true;

	const entvars_t &v = m_entity->v;
	if ((v.origin - m_closedOrigin).IsLengthGreaterThan(DoorMovedDistance))
		return true;

	for (int i = 0; i < 3; i++)
	{
		if (Q_abs(v.angles[i] - m_closedAngles[i]) > DoorMovedAngle)
			return true;
	}

	return false;
}

// ---------------------------------------------------------------------------
// CDoorManager
// ---------------------------------------------------------------------------
void CDoorManager::OnMapStart()
{
	m_references.clear();
	m_doors.clear();
	m_classified = false;
	m_nextCheckTime = 0.0f;
	Clear();
}

// Keep every name the map uses. A value of any key may be the name of
// something to fire (target, killtarget, master, netname, message of some
// triggers...): counting them all can only make a door "openable", which is
// the safe mistake. A multi_manager's keys are the names it fires.
void CDoorManager::OnKeyValue(edict_t *pEntity, const char *className, const char *key, const char *value)
{
	if (!pEntity || !key || !value)
		return;

	int index = ENTINDEX(pEntity);

	// the entity's own name and class are not references
	if (Q_strcmp(key, "targetname") && Q_strcmp(key, "classname") && value[0])
		m_references[value].push_back(index);

	if (className && !Q_strcmp(className, "multi_manager"))
	{
		static const char *const notTargets[] = { "classname", "origin", "targetname", "wait", "spawnflags", "angles", "master" };
		for (const char *other : notTargets)
		{
			if (!Q_strcmp(key, other))
				return;
		}

		// repeats of a name get "#n" added
		std::string target = key;
		size_t hash = target.find('#');
		if (hash != std::string::npos)
			target.resize(hash);

		if (!target.empty())
			m_references[target].push_back(index);
	}
}

bool CDoorManager::IsReferenced(const char *name, int self) const
{
	auto it = m_references.find(name);
	if (it == m_references.end())
		return false;

	for (int index : it->second)
	{
		if (index != self)
			return true;
	}

	return false;
}

// Buttons that fire a door: directly, or through a trigger_relay or multi_manager
void CDoorManager::FindButtons(CDoor &door) const
{
	door.m_buttons.clear();

	edict_t *pDoor = door.m_entity;
	if (FStringNull(pDoor->v.targetname))
		return;

	auto addButtons = [&](const char *name, int depth, auto &self) -> void
	{
		auto it = m_references.find(name);
		if (it == m_references.end())
			return;

		for (int index : it->second)
		{
			edict_t *pEntity = INDEXENT(index);
			if (!pEntity || pEntity->free || pEntity == pDoor || FStringNull(pEntity->v.classname))
				continue;

			const char *className = STRING(pEntity->v.classname);
			if (!Q_strcmp(className, "func_button") || !Q_strcmp(className, "func_rot_button"))
			{
				if (std::find(door.m_buttons.begin(), door.m_buttons.end(), pEntity) == door.m_buttons.end())
					door.m_buttons.push_back(pEntity);
			}
			else if (depth > 0 && !FStringNull(pEntity->v.targetname)
				&& (!Q_strcmp(className, "trigger_relay") || !Q_strcmp(className, "multi_manager")))
			{
				self(STRING(pEntity->v.targetname), depth - 1, self);
			}
		}
	};

	addButtons(STRING(pDoor->v.targetname), 1, addButtons);
}

void CDoorManager::Classify()
{
	m_doors.clear();
	m_classified = true;

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEntity = INDEXENT(i);
		if (!pEntity || pEntity->free || FStringNull(pEntity->v.classname))
			continue;

		const char *className = STRING(pEntity->v.classname);
		if (Q_strcmp(className, "func_door") && Q_strcmp(className, "func_door_rotating"))
			continue;

		entvars_t *pev = &pEntity->v;

		// "passable" doors block nothing
		if (pev->solid != SOLID_BSP)
			continue;

		// lifts have their own handling
		bool isLift = false;
		for (int l = 0; l < TheLifts.GetLiftCount(); l++)
		{
			if (TheLifts.GetLift(l)->GetEntity() == pEntity)
				isLift = true;
		}

		if (isLift)
			continue;

		CDoor door;
		door.m_entity = pEntity;
		door.m_serialNumber = pEntity->serialnumber;
		door.m_opened = false;
		door.m_closedOrigin = pev->origin;
		door.m_closedAngles = pev->angles;
		door.m_absmin = pev->absmin;
		door.m_absmax = pev->absmax;

		FindButtons(door);

		// CBaseDoor::Spawn and DoorTouch: a door with no name opens when
		// touched, one with a name only when fired (or used, if "use only")
		if (pev->spawnflags & SF_DOOR_START_OPEN_FLAG)
			door.m_kind = CDoor::STARTS_OPEN;
		else if (pev->spawnflags & SF_DOOR_USE_ONLY_FLAG)
			door.m_kind = CDoor::USE_ONLY;
		else if (FStringNull(pev->targetname))
			door.m_kind = CDoor::TOUCH;
		else if (!door.m_buttons.empty())
			door.m_kind = CDoor::BUTTON;
		else if (IsReferenced(STRING(pev->targetname), i))
			door.m_kind = CDoor::TRIGGERED;
		else if (pev->takedamage != DAMAGE_NO || pev->health > 0.0f)
			door.m_kind = CDoor::DAMAGEABLE;
		else
			door.m_kind = CDoor::SEALED;

		m_doors.push_back(door);
	}
}

// Does the walk from 'a' to 'b' go through the box? The segment is clipped
// to the box in 2D, and the body of someone walking it (from a step up to
// about head height) must overlap the box's height there.
static bool DoesWalkCrossBox(const Vector &a, const Vector &b, const Vector &lo, const Vector &hi)
{
	float t0 = 0.0f, t1 = 1.0f;
	for (int i = 0; i < 2; i++)
	{
		float d = b[i] - a[i];
		if (Q_abs(d) < 0.001f)
		{
			if (a[i] < lo[i] || a[i] > hi[i])
				return false;
			continue;
		}

		float u0 = (lo[i] - a[i]) / d;
		float u1 = (hi[i] - a[i]) / d;
		if (u0 > u1)
			std::swap(u0, u1);

		t0 = Q_max(t0, u0);
		t1 = Q_min(t1, u1);
		if (t0 > t1)
			return false;
	}

	float z0 = a.z + (b.z - a.z) * t0;
	float z1 = a.z + (b.z - a.z) * t1;
	float bodyLo = Q_min(z0, z1) + StepHeight;
	float bodyHi = Q_max(z0, z1) + HalfHumanHeight + 24.0f;

	return bodyLo < hi.z && bodyHi > lo.z;
}

void CDoorManager::BlockLinks()
{
	m_blocked.clear();

	for (int d = 0; d < (int)m_doors.size(); d++)
	{
		const CDoor &door = m_doors[d];
		if (!door.IsBlocking())
			continue;

		Vector lo = door.m_absmin - Vector(DoorPad, DoorPad, 0.0f);
		Vector hi = door.m_absmax + Vector(DoorPad, DoorPad, 0.0f);

		for (CNavArea *area : TheNavAreaList)
		{
			const Vector &center = *area->GetCenter();

			for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
			{
				for (const NavConnect &connect : *area->GetAdjacentList((NavDirType)dir))
				{
					const CNavArea *to = connect.area;
					if (!to)
						continue;

					// quick reject: nothing between the two centers is near the door
					const Vector &toCenter = *to->GetCenter();
					if (Q_max(center.x, toCenter.x) < lo.x || Q_min(center.x, toCenter.x) > hi.x
						|| Q_max(center.y, toCenter.y) < lo.y || Q_min(center.y, toCenter.y) > hi.y)
						continue;

					// the walk: our center, the edge we share, their center
					Vector portal;
					float halfWidth;
					area->ComputePortal(to, (NavDirType)dir, &portal, &halfWidth);
					portal.z = area->GetZ(&portal);

					if (DoesWalkCrossBox(center, portal, lo, hi) || DoesWalkCrossBox(portal, toCenter, lo, hi))
						m_blocked[{ area, to }] = d;
				}
			}
		}
	}
}

// Flood the mesh from the spawn points, along every way a bot can go: floor
// links, ladders and lifts. With 'useBlocks', not through sealed doors.
static void FloodFromSpawns(std::set<const CNavArea *> &reached, bool useBlocks)
{
	reached.clear();
	std::vector<CNavArea *> open;

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEntity = INDEXENT(i);
		if (!pEntity || pEntity->free || FStringNull(pEntity->v.classname))
			continue;

		if (Q_strnicmp(STRING(pEntity->v.classname), "info_player_", 12) != 0)
			continue;

		Vector pos = pEntity->v.origin;
		CNavArea *area = TheNavAreaGrid.GetNavArea(&pos);
		if (!area)
			area = TheNavAreaGrid.GetNearestNavArea(&pos);

		if (area && reached.insert(area).second)
			open.push_back(area);
	}

	auto visit = [&](CNavArea *area)
	{
		if (area && reached.insert(area).second)
			open.push_back(area);
	};

	while (!open.empty())
	{
		CNavArea *area = open.back();
		open.pop_back();

		for (int dir = 0; dir < NUM_DIRECTIONS; dir++)
		{
			for (const NavConnect &connect : *area->GetAdjacentList((NavDirType)dir))
			{
				if (useBlocks && TheDoors.IsLinkBlocked(area, connect.area))
					continue;

				visit(connect.area);
			}
		}

		for (const CNavLadder *ladder : *area->GetLadderList(LADDER_UP))
		{
			visit(ladder->m_topForwardArea);
			visit(ladder->m_topLeftArea);
			visit(ladder->m_topRightArea);
			visit(ladder->m_topBehindArea);
		}

		for (const CNavLadder *ladder : *area->GetLadderList(LADDER_DOWN))
			visit(ladder->m_bottomArea);

		if (const NavLiftLinkList *lifts = GetNavLiftLinks(area))
		{
			for (const NavLiftLink &link : *lifts)
				visit(link.area);
		}
	}
}

// Areas the spawn points reach, but only through a sealed door. Areas no
// spawn point reached in the first place are left alone: that's the mesh's
// business, not the doors'.
void CDoorManager::ComputeSealedOff()
{
	m_sealedOff.clear();

	if (m_blocked.empty())
		return;

	std::set<const CNavArea *> all, open;
	FloodFromSpawns(all, false);
	FloodFromSpawns(open, true);

	for (const CNavArea *area : all)
	{
		if (!open.count(area))
			m_sealedOff.insert(area);
	}
}

void CDoorManager::Build()
{
	Clear();

	if (TheNavAreaList.empty())
		return;

	if (!m_classified)
		Classify();

	BlockLinks();
	ComputeSealedOff();

	if (m_doors.empty())
		return;

	int count[CDoor::NUM_KINDS] = {};
	for (const CDoor &door : m_doors)
		count[door.m_kind]++;

	CONSOLE_ECHO("[TSUGIBOT] Found %d door(s) on '%s': %d sealed (%d nav link(s) blocked, %d area(s) cut off), %d button-opened, %d use-only, %d other.\n",
		(int)m_doors.size(), STRING(gpGlobals->mapname), count[CDoor::SEALED], (int)m_blocked.size(), (int)m_sealedOff.size(),
		count[CDoor::BUTTON], count[CDoor::USE_ONLY], (int)m_doors.size() - count[CDoor::SEALED] - count[CDoor::BUTTON] - count[CDoor::USE_ONLY]);
}

void CDoorManager::Update()
{
	// the clock starts over with each map
	if (m_nextCheckTime > gpGlobals->time + DoorCheckInterval)
		m_nextCheckTime = 0.0f;

	if (gpGlobals->time < m_nextCheckTime)
		return;

	m_nextCheckTime = gpGlobals->time + DoorCheckInterval;

	bool changed = false;
	for (CDoor &door : m_doors)
	{
		if (!door.IsBlocking() || !door.HasMoved())
			continue;

		// something opened it after all: it's a way through for the rest of the map
		door.m_opened = true;
		changed = true;

		const char *name = (door.m_entity && !door.m_entity->free && !FStringNull(door.m_entity->v.targetname)) ? STRING(door.m_entity->v.targetname) : "?";
		CONSOLE_ECHO("[TSUGIBOT] Sealed door '%s' moved: bots may go through it now.\n", name);
	}

	if (changed && !TheNavAreaList.empty())
	{
		BlockLinks();
		ComputeSealedOff();
	}
}

void CDoorManager::Clear()
{
	m_blocked.clear();
	m_sealedOff.clear();
}

void CDoorManager::OnAreaDestroyed(const CNavArea *area)
{
	m_sealedOff.erase(area);

	for (auto it = m_blocked.begin(); it != m_blocked.end();)
	{
		if (it->first.from == area || it->first.to == area)
			it = m_blocked.erase(it);
		else
			++it;
	}
}

bool CDoorManager::IsLinkBlocked(const CNavArea *from, const CNavArea *to) const
{
	if (m_blocked.empty())
		return false;

	return m_blocked.count({ from, to }) != 0;
}

bool CDoorManager::IsSealedOff(const CNavArea *area) const
{
	if (m_sealedOff.empty())
		return false;

	return m_sealedOff.count(area) != 0;
}
