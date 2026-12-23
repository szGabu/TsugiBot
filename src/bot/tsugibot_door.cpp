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

bool CDoor::IsMoving() const
{
	if (!m_entity || m_entity->free || m_entity->serialnumber != m_serialNumber)
		return false;

	return m_entity->v.velocity.IsLengthGreaterThan(0.1f) || m_entity->v.avelocity.IsLengthGreaterThan(0.1f);
}

Vector CDoor::GetClosestPoint(const Vector &pos) const
{
	Vector close;
	for (int i = 0; i < 3; i++)
		close[i] = Q_max(m_absmin[i], Q_min(pos[i], m_absmax[i]));

	return close;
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
static bool DoesWalkCrossBox(const Vector &a, const Vector &b, const Vector &lo, const Vector &hi, float *fraction = nullptr)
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

	if (fraction)
		*fraction = t0;

	return bodyLo < hi.z && bodyHi > lo.z;
}

void CDoorManager::BlockLinks()
{
	m_blocked.clear();
	m_doorLinks.clear();

	for (int d = 0; d < (int)m_doors.size(); d++)
	{
		const CDoor &door = m_doors[d];
		if (!door.IsBlocking() && !door.IsBotOpened())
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

					if (!DoesWalkCrossBox(center, portal, lo, hi) && !DoesWalkCrossBox(portal, toCenter, lo, hi))
						continue;

					if (door.IsBlocking())
						m_blocked[{ area, to }] = d;
					else
						m_doorLinks[{ area, to }].push_back(d);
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
	m_doorLinks.clear();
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

	for (auto it = m_doorLinks.begin(); it != m_doorLinks.end();)
	{
		if (it->first.from == area || it->first.to == area)
			it = m_doorLinks.erase(it);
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

const std::vector<int> *CDoorManager::GetLinkDoors(const CNavArea *from, const CNavArea *to) const
{
	if (m_doorLinks.empty())
		return nullptr;

	auto it = m_doorLinks.find({ from, to });
	return (it == m_doorLinks.end()) ? nullptr : &it->second;
}

int CDoorManager::FindDoorOnWalk(const Vector &a, const Vector &b, float *fraction) const
{
	int first = -1;
	float firstFraction = 2.0f;

	for (int d = 0; d < (int)m_doors.size(); d++)
	{
		const CDoor &door = m_doors[d];
		if (!door.IsBotOpened())
			continue;

		float t;
		Vector lo = door.m_absmin - Vector(DoorPad, DoorPad, 0.0f);
		Vector hi = door.m_absmax + Vector(DoorPad, DoorPad, 0.0f);
		if (!DoesWalkCrossBox(a, b, lo, hi, &t) || t >= firstFraction)
			continue;

		// open: nothing in the way
		if (!door.IsShut() && !door.IsMoving())
			continue;

		first = d;
		firstFraction = t;
	}

	if (fraction && first >= 0)
		*fraction = firstFraction;

	return first;
}

// ---------------------------------------------------------------------------
// CTsugiBot: opening the doors on our path
// ---------------------------------------------------------------------------

// how far ahead on our path a shut door gets our attention
static const float DoorNoticeRange = 150.0f;

// how long we try one door before giving up on it, and for how long
static const float DoorGiveUpTime = 20.0f;
static const float DoorAvoidTime = 60.0f;
static const int DoorMaxTries = 3;			// uses and button presses that didn't let us through
static const int DoorMaxUses = 2;			// of those, uses of the door itself (it may be locked)

// after this long away from a door, start over with it
static const float DoorForgetTime = 15.0f;

// The game's +use reaches entities whose box is within 64 of our center.
// Walk up to UseRange, and stay clear of a door that is about to swing.
static const float DoorUseRange = 48.0f;

// how long a walk to a button may be: when we see the button from the door,
// and when we don't
static const float DoorVisibleButtonRange = 1000.0f;
static const float DoorNearbyButtonRange = 400.0f;

// func_button spawnflag (dlls/buttons.cpp): pressed by touch, not by +use
static const int SF_BUTTON_TOUCH_ONLY_FLAG = 256;

static float RangeToBox(const Vector &pos, const Vector &lo, const Vector &hi, bool only2D = false)
{
	Vector delta;
	for (int i = 0; i < 3; i++)
		delta[i] = pos[i] - Q_max(lo[i], Q_min(pos[i], hi[i]));

	return only2D ? delta.Length2D() : delta.Length();
}

static bool CanSeeButton(const Vector &from, edict_t *pButton, edict_t *pIgnore)
{
	TraceResult result;
	Vector center = (pButton->v.absmin + pButton->v.absmax) * 0.5f;
	UTIL_TraceLine(from, center, ignore_monsters, ignore_glass, pIgnore, &result);
	return result.flFraction >= 1.0f || result.pHit == pButton;
}

// Short, plain walks only: no ladders, lifts, jumps, drops or shut doors
class DoorButtonPathCost
{
public:
	DoorButtonPathCost(float maxCost) : m_maxCost(maxCost) {}

	float operator()(CNavArea *area, CNavArea *fromArea, const CNavLadder *ladder)
	{
		if (!fromArea)
			return 0.0f;

		if (ladder || g_navBuildPathHow > GO_WEST || (area->GetAttributes() & (NAV_CROUCH | NAV_JUMP)))
			return -1.0f;

		if (!area->IsConnected(fromArea, NUM_DIRECTIONS))
			return -1.0f;

		if (const std::vector<int> *doors = TheDoors.GetLinkDoors(fromArea, area))
		{
			for (int d : *doors)
			{
				if (TheDoors.GetDoor(d)->IsShut())
					return -1.0f;
			}
		}

		float cost = fromArea->GetCostSoFar() + (*area->GetCenter() - *fromArea->GetCenter()).Length();
		return cost > m_maxCost ? -1.0f : cost;
	}

private:
	float m_maxCost;
};

void CTsugiBot::ResetDoorMovement()
{
	m_door = -1;
	m_doorTries = 0;
	m_doorButton = nullptr;
	m_doorRouteLength = 0;
	m_doorRouteIndex = 0;
	m_doorTimestamp = m_doorActiveTimestamp = m_doorPressTimestamp = m_doorButtonTimestamp = -9999.9f;
	m_doorPatience = 0.0f;

	for (int i = 0; i < MAX_AVOIDED_DOORS; i++)
	{
		m_avoidedDoor[i].door = -1;
		m_avoidedDoor[i].until = 0.0f;
	}
}

bool CTsugiBot::IsDoorAvoided(int door) const
{
	for (int i = 0; i < MAX_AVOIDED_DOORS; i++)
	{
		if (m_avoidedDoor[i].door == door && gpGlobals->time < m_avoidedDoor[i].until)
			return true;
	}

	return false;
}

void CTsugiBot::AvoidDoor(int door, float duration)
{
	// reuse this door's slot, or the one that runs out first
	int slot = 0;
	for (int i = 0; i < MAX_AVOIDED_DOORS; i++)
	{
		if (m_avoidedDoor[i].door == door)
		{
			slot = i;
			break;
		}

		if (m_avoidedDoor[i].until < m_avoidedDoor[slot].until)
			slot = i;
	}

	m_avoidedDoor[slot].door = door;
	m_avoidedDoor[slot].until = gpGlobals->time + duration;
}

float CTsugiBot::GetDoorPathCost(const CNavArea *from, const CNavArea *to) const
{
	const std::vector<int> *doors = TheDoors.GetLinkDoors(from, to);
	if (!doors)
		return 0.0f;

	float cost = 0.0f;
	for (int d : *doors)
	{
		const CDoor *door = TheDoors.GetDoor(d);
		if (!door->IsShut())
			continue;

		// skip the ones we gave up on, while they stay shut
		if (IsDoorAvoided(d))
			return -1.0f;

		// we just pressed something to open it
		if (d == m_door && gpGlobals->time - m_doorPressTimestamp < m_doorPatience)
			continue;

		const float usePenalty = 100.0f;
		const float buttonPenalty = 400.0f;
		cost += (door->GetKind() == CDoor::USE_ONLY) ? usePenalty : buttonPenalty;
	}

	return cost;
}

// The first door on our path that has to be opened, within maxRange of us
int CTsugiBot::FindDoorOnPath(float maxRange, Vector *crossing) const
{
	if (TheDoors.GetDoorCount() == 0)
		return -1;

	Vector from(pev->origin.x, pev->origin.y, GetFeetZ());
	float along = 0.0f;

	for (int i = m_pathIndex; i < m_pathLength && along < maxRange; i++)
	{
		// ladders and lifts have their own movement
		if (m_path[i].ladder || m_path[i].how == GO_LIFT)
			break;

		const Vector &to = m_path[i].pos;
		float length = (to - from).Length2D();

		float t;
		int door = TheDoors.FindDoorOnWalk(from, to, &t);
		if (door >= 0)
		{
			if (along + t * length > maxRange)
				return -1;

			if (crossing)
				*crossing = from + (to - from) * t;

			return door;
		}

		along += length;
		from = to;
	}

	return -1;
}

// Pick a button that opens the door: one we see from here, or one close by.
// Fills in the way to it. Returns false if there is none we would walk to.
bool CTsugiBot::FindDoorButton(const CDoor *door)
{
	CNavArea *startArea = m_lastKnownArea;
	if (!startArea)
		return false;

	m_doorButton = nullptr;
	float bestLength = 9999999.9f;
	Vector eyes = EyePosition();

	for (edict_t *pButton : door->GetButtons())
	{
		// shot open, or already gone
		if (!pButton || pButton->free || pButton->v.takedamage != DAMAGE_NO)
			continue;

		const Vector &lo = pButton->v.absmin;
		const Vector &hi = pButton->v.absmax;
		Vector center = (lo + hi) * 0.5f;

		float maxLength = CanSeeButton(eyes, pButton, edict()) ? DoorVisibleButtonRange : DoorNearbyButtonRange;
		if (RangeToBox(pev->origin, lo, hi) > maxLength)
			continue;

		// where to stand to press it
		CNavArea *standArea = nullptr;
		Vector stand;
		float standRange = DoorUseRange;
		for (CNavArea *area : TheNavAreaList)
		{
			Vector close;
			area->GetClosestPointOnArea(&center, &close);
			close.z += HalfHumanHeight;

			float range = RangeToBox(close, lo, hi);
			if (range >= standRange || !CanSeeButton(close + Vector(0.0f, 0.0f, 28.0f), pButton, edict()))
				continue;

			standArea = area;
			stand = close;
			standRange = range;
		}

		if (!standArea)
			continue;

		// the walk there. Costs go from area center to area center, so leave some slack.
		DoorButtonPathCost cost(maxLength * 1.5f);
		if (!NavAreaBuildPath(startArea, standArea, &stand, cost))
			continue;

		CNavArea *areas[MAX_DOOR_ROUTE];
		int count = 0;
		for (CNavArea *area = standArea; area && count < MAX_DOOR_ROUTE; area = area->GetParent())
			areas[count++] = area;

		if (areas[count - 1] != startArea)
			continue;	// too many steps

		Vector route[MAX_DOOR_ROUTE];
		int routeLength = 0;
		float length = 0.0f;
		bool clear = true;
		Vector pos(pev->origin.x, pev->origin.y, GetFeetZ());

		for (int i = count - 1; i >= 0 && clear; i--)
		{
			Vector next;
			if (i > 0)
			{
				NavDirType dir = (NavDirType)areas[i - 1]->GetParentHow();
				areas[i]->ComputeClosestPointInPortal(areas[i - 1], dir, &pos, &next);
				AddDirectionVector(&next, dir, 5.0f);
				next.z = areas[i]->GetZ(&next);
			}
			else
				next = stand - Vector(0.0f, 0.0f, HalfHumanHeight);

			// an area can span both sides of a door
			clear = TheDoors.FindDoorOnWalk(pos, next) < 0;
			length += (next - pos).Length();
			route[routeLength++] = next;
			pos = next;
		}

		if (!clear || length > maxLength || length >= bestLength)
			continue;

		bestLength = length;
		m_doorButton = pButton;
		m_doorRouteLength = routeLength;
		m_doorRouteIndex = 0;
		for (int i = 0; i < routeLength; i++)
			m_doorRoute[i] = route[i];
	}

	return m_doorButton != nullptr;
}

// Follow the way to the button and press it. Returns true when pressed.
bool CTsugiBot::PressDoorButton()
{
	const Vector &lo = m_doorButton->v.absmin;
	const Vector &hi = m_doorButton->v.absmax;
	Vector center = (lo + hi) * 0.5f;
	bool touchOnly = (m_doorButton->v.spawnflags & SF_BUTTON_TOUCH_ONLY_FLAG) != 0;

	const float reached = 24.0f;
	while (m_doorRouteIndex < m_doorRouteLength && (m_doorRoute[m_doorRouteIndex] - pev->origin).Make2D().IsLengthLessThan(reached))
		m_doorRouteIndex++;

	if (m_doorRouteIndex >= m_doorRouteLength - 1)
	{
		SetLookAt("Door button", &center, PRIORITY_HIGH, 0.5f);

		if (touchOnly)
		{
			// bumping into it is enough
			const float touchRange = HalfHumanWidth + 2.0f;
			if (RangeToBox(pev->origin, lo, hi, true) < touchRange)
				return true;
		}
		else if (RangeToBox(pev->origin, lo, hi) < DoorUseRange && CanSeeButton(EyePosition(), m_doorButton, edict()))
		{
			if (!IsLookingAtPosition(&center))
				return false;

			UseEnvironment();
			return true;
		}
	}

	bool onRoute = m_doorRouteIndex < m_doorRouteLength;
	Vector goal = onRoute ? m_doorRoute[m_doorRouteIndex] : Vector(center.x, center.y, GetFeetZ());

	m_forwardAngle = UTIL_VecToYaw(goal - pev->origin);
	m_lookAheadAngle = m_forwardAngle;

	Run();
	if (onRoute && m_doorRouteIndex < m_doorRouteLength - 1)
		FeelerReflexAdjustment(&goal);

	MoveTowardsPosition(&goal, false);
	return false;
}

// Plan the way to our goal again, from where the button left us
void CTsugiBot::ResumePathAfterDoorButton()
{
	m_doorButton = nullptr;

	CNavArea *goalArea = m_path[m_pathLength - 1].area;
	Vector goal = GetPathEndpoint();

	m_repathTimer.Invalidate();
	ComputePath(goalArea, &goal, FASTEST_ROUTE);
}

void CTsugiBot::GiveUpOnDoor()
{
	PrintIfWatched("Can't open this door - giving up on it\n");
	AvoidDoor(m_door, DoorAvoidTime);
	m_door = -1;
	m_doorButton = nullptr;
	Run();
	DestroyPath();
}

// Open the use-only and button doors on our path. Returns true while it
// drives our movement. Can destroy the path.
bool CTsugiBot::UpdateDoorMovement()
{
	if (m_pathLength == 0 || m_pathIndex >= m_pathLength)
		return false;

	// fights come first
	if (IsAttacking() && IsEnemyVisible())
	{
		m_doorButton = nullptr;
		return false;
	}

	// on our way to a button
	if (m_doorButton)
	{
		const CDoor *door = TheDoors.GetDoor(m_door);
		bool lost = !door || m_doorButton->free || gpGlobals->time - m_doorActiveTimestamp > 1.0f;

		if (!lost && !door->IsShut())
		{
			// someone else opened it
			ResumePathAfterDoorButton();
			return true;
		}

		// we may have a new path that doesn't need the door
		if (!lost && FindDoorOnPath(9999999.9f) == m_door)
		{
			m_doorActiveTimestamp = gpGlobals->time;
			ResetStuckMonitor();

			const float maxWalkTime = 10.0f;
			if (PressDoorButton())
			{
				PrintIfWatched("Pressed a door's button\n");
				m_doorTries++;
				m_doorPressTimestamp = gpGlobals->time;
				m_doorPatience = 4.0f;		// a multi_manager may take its time
				ResumePathAfterDoorButton();
			}
			else if (gpGlobals->time - m_doorButtonTimestamp > maxWalkTime)
				GiveUpOnDoor();

			return true;
		}

		m_doorButton = nullptr;
	}

	Vector crossing;
	int index = FindDoorOnPath(DoorNoticeRange, &crossing);
	if (index < 0 || IsDoorAvoided(index))
		return false;

	const CDoor *door = TheDoors.GetDoor(index);

	if (index != m_door || gpGlobals->time - m_doorActiveTimestamp > DoorForgetTime)
	{
		m_door = index;
		m_doorTries = 0;
		m_doorPressTimestamp = -9999.9f;
		m_doorPatience = 0.0f;
		m_doorTimestamp = gpGlobals->time;
	}
	else if (gpGlobals->time - m_doorActiveTimestamp > 3.0f)
		m_doorTimestamp = gpGlobals->time;

	m_doorActiveTimestamp = gpGlobals->time;

	if (gpGlobals->time - m_doorTimestamp > DoorGiveUpTime)
	{
		GiveUpOnDoor();
		return true;
	}

	m_lookAheadAngle = UTIL_VecToYaw(crossing - pev->origin);

	Vector closest = door->GetClosestPoint(pev->origin);
	float range = (closest - pev->origin).Length();

	if (!door->IsShut())
	{
		// moving: wait until there is room for us
		TraceResult result;
		Vector ahead = crossing - pev->origin;
		ahead.z = 0.0f;
		float distance = ahead.NormalizeInPlace();
		UTIL_TraceHull(pev->origin, pev->origin + ahead * (distance + 2.0f * HalfHumanWidth), ignore_monsters, human_hull, edict(), &result);
		if (result.pHit != door->GetEntity())
			return false;

		// it opened for us: this one works
		m_doorTries = 0;
		ResetStuckMonitor();
		return true;
	}

	bool waiting = gpGlobals->time - m_doorPressTimestamp < m_doorPatience;
	bool useDoor = door->GetKind() == CDoor::USE_ONLY && m_doorTries < DoorMaxUses;

	if (!waiting && !useDoor)
	{
		if (m_doorTries >= DoorMaxTries || !FindDoorButton(door))
		{
			GiveUpOnDoor();
			return true;
		}

		PrintIfWatched("Going to a door's button\n");
		m_doorButtonTimestamp = gpGlobals->time;
		ResetStuckMonitor();
		return true;
	}

	ResetStuckMonitor();

	// walk up to it
	if (range > DoorUseRange)
	{
		Run();
		MoveTowardsPosition(&crossing, false);
		return true;
	}

	if (waiting)
		return true;

	// the game compares our view with the nearest part of the door
	Vector spot = door->GetClosestPoint(EyePosition());
	SetLookAt("Door", &spot, PRIORITY_HIGH, 0.5f);
	if (IsLookingAtPosition(&spot))
	{
		UseEnvironment();
		PrintIfWatched("Used a door\n");
		m_doorTries++;
		m_doorPressTimestamp = gpGlobals->time;
		m_doorPatience = 1.5f;
	}

	return true;
}
