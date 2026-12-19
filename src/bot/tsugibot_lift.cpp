// tsugibot_lift.cpp - finding lifts and their buttons, and linking their
// stops in the nav mesh. See tsugibot_lift.h.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_lift.h"

CLiftManager TheLifts;
NavTraverseType g_navBuildPathHow = NUM_TRAVERSE_TYPES;

// func_door spawnflags (dlls/doors.h)
static const int SF_DOOR_START_OPEN_FLAG = 1;
static const int SF_DOOR_USE_ONLY_FLAG = 256;

// how far a floor may be from a stop's floor and still be "at" that stop
static const float LiftLevelTolerance = 20.0f;

// how far out from a lift an area may start and still be a landing of it
static const float LiftLandingRange = 40.0f;

const NavLiftLinkList *GetNavLiftLinks(const CNavArea *area)
{
	return TheLifts.GetLinks(area);
}

void NavLift_OnAreaDestroyed(const CNavArea *area)
{
	if (area)
		TheLifts.OnAreaDestroyed(area);
	else
		TheLifts.ClearLinks();
}

// ---------------------------------------------------------------------------
// CLift
// ---------------------------------------------------------------------------
bool CLift::IsValid() const
{
	return m_entity && !m_entity->free && m_entity->serialnumber == m_serialNumber;
}

float CLift::GetSurfaceZ() const
{
	return m_entity->v.origin.z + m_surfaceOffset;
}

bool CLift::IsMoving() const
{
	return m_entity->v.velocity.IsLengthGreaterThan(0.5f);
}

int CLift::GetCurrentStop() const
{
	if (IsMoving())
		return -1;

	const float closeEnough = 4.0f;
	for (int i = 0; i < NUM_STOPS; i++)
	{
		if (Q_abs(m_entity->v.origin.z - m_stopZ[i]) < closeEnough)
			return i;
	}

	return -1;
}

Vector CLift::GetCenter(int stop) const
{
	return Vector((m_lo.x + m_hi.x) * 0.5f, (m_lo.y + m_hi.y) * 0.5f, GetStopSurfaceZ(stop));
}

Vector CLift::GetCenter() const
{
	return Vector((m_lo.x + m_hi.x) * 0.5f, (m_lo.y + m_hi.y) * 0.5f, GetSurfaceZ());
}

bool CLift::IsInFootprint(const Vector &pos, float inset) const
{
	return pos.x > m_lo.x + inset && pos.x < m_hi.x - inset
		&& pos.y > m_lo.y + inset && pos.y < m_hi.y - inset;
}

bool CLift::IsStandingOn(edict_t *pPlayer) const
{
	if (pPlayer->v.groundentity == m_entity)
		return true;

	// the ground entity isn't always set by every engine for pushers: check the feet too
	float feet = pPlayer->v.absmin.z;
	return (pPlayer->v.flags & FL_ONGROUND) && IsInFootprint(pPlayer->v.origin, -8.0f) && Q_abs(feet - GetSurfaceZ()) < 6.0f;
}

bool CLift::DoesSegmentCross(const Vector &from, const Vector &to) const
{
	// sample the segment, it is short
	const float step = 8.0f;
	Vector2D delta(to.x - from.x, to.y - from.y);
	float length = delta.Length();
	int count = (int)(length / step) + 1;

	for (int i = 0; i <= count; i++)
	{
		float t = (float)i / count;
		Vector pos(from.x + delta.x * t, from.y + delta.y * t, from.z);
		if (IsInFootprint(pos, 4.0f))
			return true;
	}

	return false;
}

Vector CLift::ClampToFootprint(const Vector &pos, float inset) const
{
	return Vector(Q_max(m_lo.x + inset, Q_min(m_hi.x - inset, pos.x)), Q_max(m_lo.y + inset, Q_min(m_hi.y - inset, pos.y)), pos.z);
}

float CLift::GetRangeToFootprint(const Vector &pos) const
{
	Vector2D close(Q_max(m_lo.x, Q_min(m_hi.x, pos.x)), Q_max(m_lo.y, Q_min(m_hi.y, pos.y)));
	return (Vector2D(pos.x, pos.y) - close).Length();
}

int CLift::GetStopAtHeight(float z, float tolerance) const
{
	int best = -1;
	float bestDist = tolerance;
	for (int i = 0; i < NUM_STOPS; i++)
	{
		float dist = Q_abs(z - GetStopSurfaceZ(i));
		if (dist <= bestDist)
		{
			best = i;
			bestDist = dist;
		}
	}

	return best;
}

// ---------------------------------------------------------------------------
// CLiftManager
// ---------------------------------------------------------------------------
void CLiftManager::OnMapStart()
{
	m_keyValues.clear();
	m_lifts.clear();
	m_links.clear();
}

void CLiftManager::OnKeyValue(edict_t *pEntity, const char *className, const char *key, const char *value)
{
	if (!pEntity || !className || !key || !value)
		return;

	bool keep = false;
	if (!Q_strcmp(className, "func_door") && !Q_strcmp(key, "lip"))
		keep = true;
	else if ((!Q_strcmp(className, "func_plat") || !Q_strcmp(className, "func_platrot")) && !Q_strcmp(key, "height"))
		keep = true;
	else if (!Q_strcmp(className, "multi_manager"))
	{
		// every other key of a multi_manager is the name of something it fires
		static const char *const notTargets[] = { "classname", "origin", "targetname", "wait", "spawnflags", "angles", "master" };
		keep = true;
		for (const char *other : notTargets)
		{
			if (!Q_strcmp(key, other))
				keep = false;
		}
	}

	if (keep)
		m_keyValues[ENTINDEX(pEntity)][key] = value;
}

static bool IsNamed(string_t name, const char *value)
{
	return !FStringNull(name) && !Q_strcmp(STRING(name), value);
}

// Does this multi_manager fire 'name'? Its keys are target names, with "#n"
// added to repeats.
static bool MultiManagerFires(const std::map<std::string, std::string> &keys, const char *name)
{
	for (const auto &kv : keys)
	{
		std::string target = kv.first;
		size_t hash = target.find('#');
		if (hash != std::string::npos)
			target.resize(hash);

		if (!Q_strcmp(target.c_str(), name))
			return true;
	}

	return false;
}

void CLiftManager::FindButtons(CLift &lift)
{
	lift.m_buttons.clear();

	if (FStringNull(lift.m_entity->v.targetname))
		return;

	const char *liftName = STRING(lift.m_entity->v.targetname);

	// names that fire the lift: its own, and every relay or multi_manager that fires it
	std::vector<std::string> names;
	names.push_back(liftName);

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEntity = INDEXENT(i);
		if (!pEntity || pEntity->free || FStringNull(pEntity->v.classname) || FStringNull(pEntity->v.targetname))
			continue;

		const char *className = STRING(pEntity->v.classname);
		bool fires = false;
		if (!Q_strcmp(className, "trigger_relay"))
			fires = IsNamed(pEntity->v.target, liftName);
		else if (!Q_strcmp(className, "multi_manager"))
		{
			auto it = m_keyValues.find(i);
			fires = (it != m_keyValues.end() && MultiManagerFires(it->second, liftName));
		}

		if (fires)
			names.push_back(STRING(pEntity->v.targetname));
	}

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEntity = INDEXENT(i);
		if (!pEntity || pEntity->free || FStringNull(pEntity->v.classname) || FStringNull(pEntity->v.target))
			continue;

		const char *className = STRING(pEntity->v.classname);
		if (Q_strcmp(className, "func_button") && Q_strcmp(className, "func_rot_button"))
			continue;

		for (const std::string &name : names)
		{
			if (IsNamed(pEntity->v.target, name.c_str()))
			{
				lift.m_buttons.push_back(pEntity);
				break;
			}
		}
	}
}

void CLiftManager::Build()
{
	m_lifts.clear();
	m_links.clear();

	if (TheNavAreaList.empty())
		return;

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEntity = INDEXENT(i);
		if (!pEntity || pEntity->free || FStringNull(pEntity->v.classname))
			continue;

		const char *className = STRING(pEntity->v.classname);
		bool isDoor = !Q_strcmp(className, "func_door");
		bool isPlat = !Q_strcmp(className, "func_plat") || !Q_strcmp(className, "func_platrot");
		if (!isDoor && !isPlat)
			continue;

		entvars_t *pev = &pEntity->v;
		if (pev->solid != SOLID_BSP || pev->movetype != MOVETYPE_PUSH)
			continue;

		auto kv = m_keyValues.find(i);
		auto keyValue = [&](const char *key) -> float
		{
			if (kv == m_keyValues.end())
				return 0.0f;

			auto it = kv->second.find(key);
			return (it == kv->second.end()) ? 0.0f : (float)Q_atof(it->second.c_str());
		};

		CLift lift;
		lift.m_entity = pEntity;
		lift.m_serialNumber = pEntity->serialnumber;
		lift.m_isPlat = isPlat;
		lift.m_needsTrigger = !FStringNull(pev->targetname);
		lift.m_isUseOnly = isDoor && (pev->spawnflags & SF_DOOR_USE_ONLY_FLAG);

		float here = pev->origin.z;
		float there;

		if (isDoor)
		{
			// CBaseDoor::Spawn: only doors that move up or down are lifts
			if (Q_abs(pev->movedir.z) < 0.7f)
				continue;

			Vector move = pev->movedir * (Q_abs(pev->movedir.x * (pev->size.x - 2)) + Q_abs(pev->movedir.y * (pev->size.y - 2)) + Q_abs(pev->movedir.z * (pev->size.z - 2)) - keyValue("lip"));

			// the door rests at its first position; a door that starts open swapped them
			there = (pev->spawnflags & SF_DOOR_START_OPEN_FLAG) ? here - move.z : here + move.z;
		}
		else
		{
			// CFuncPlat::Setup: the top is where the mapper put it, the bottom
			// is 'height' (or the plat's height less 8) below. A named plat
			// waits at the top, any other one at the bottom.
			float height = keyValue("height");
			if (height == 0.0f)
				height = pev->size.z - 8.0f;

			there = lift.m_needsTrigger ? here - height : here + height;
		}

		// too short a ride to matter: a step, or a door that only rises a little
		const float minTravel = 32.0f;
		if (Q_abs(there - here) < minTravel)
			continue;

		lift.m_stopZ[CLift::LOWER] = Q_min(here, there);
		lift.m_stopZ[CLift::UPPER] = Q_max(here, there);

		// the engine pads a brush entity's absolute box by one unit
		lift.m_surfaceOffset = (pev->absmax.z - 1.0f) - pev->origin.z;
		lift.m_thickness = pev->size.z;
		lift.m_lo = Vector2D(pev->absmin.x + 1.0f, pev->absmin.y + 1.0f);
		lift.m_hi = Vector2D(pev->absmax.x - 1.0f, pev->absmax.y - 1.0f);

		// must hold a player
		if (lift.m_hi.x - lift.m_lo.x < 2.0f * HalfHumanWidth || lift.m_hi.y - lift.m_lo.y < 2.0f * HalfHumanWidth)
			continue;

		FindButtons(lift);
		m_lifts.push_back(lift);

		LinkStops((int)m_lifts.size() - 1);

		// a "lift" no area stands on (a door that slides into the ceiling) links nothing
		if (m_lifts.back().m_entity == nullptr)
			m_lifts.pop_back();
	}

	int links = 0;
	for (const auto &it : m_links)
		links += (int)it.second.size();

	if (!m_lifts.empty())
		CONSOLE_ECHO("[TSUGIBOT] Found %d lift(s) on '%s', with %d link(s) between floors.\n", (int)m_lifts.size(), STRING(gpGlobals->mapname), links);
}

void CLiftManager::LinkStops(int liftIndex)
{
	CLift &lift = m_lifts[liftIndex];

	// areas at each stop: "platforms" lie over the lift (its floor, or the
	// bottom of the shaft under it), "landings" are the floors next to it
	struct StopArea
	{
		CNavArea *area;
		bool isPlatform;
	};
	std::vector<StopArea> atStop[CLift::NUM_STOPS];

	Vector2D center((lift.m_lo.x + lift.m_hi.x) * 0.5f, (lift.m_lo.y + lift.m_hi.y) * 0.5f);

	for (CNavArea *area : TheNavAreaList)
	{
		const Extent *ext = area->GetExtent();

		// overlap with the lift, and with the ring around it
		bool overPlatform = ext->lo.x < lift.m_hi.x - 8.0f && ext->hi.x > lift.m_lo.x + 8.0f
			&& ext->lo.y < lift.m_hi.y - 8.0f && ext->hi.y > lift.m_lo.y + 8.0f;
		bool nearLift = ext->lo.x < lift.m_hi.x + LiftLandingRange && ext->hi.x > lift.m_lo.x - LiftLandingRange
			&& ext->lo.y < lift.m_hi.y + LiftLandingRange && ext->hi.y > lift.m_lo.y - LiftLandingRange;

		if (!nearLift)
			continue;

		// floor height of the area where it is closest to the lift
		float x = Q_max(ext->lo.x, Q_min(ext->hi.x, center.x));
		float y = Q_max(ext->lo.y, Q_min(ext->hi.y, center.y));
		float z = area->GetZ(x, y);

		for (int stop = 0; stop < CLift::NUM_STOPS; stop++)
		{
			float surface = lift.GetStopSurfaceZ(stop);

			if (overPlatform)
			{
				// the lift's own floor, or the bottom of the shaft when the lift was elsewhere
				float below = Q_min(lift.m_thickness, 64.0f) + LiftLevelTolerance;
				if (z <= surface + LiftLevelTolerance && z >= surface - below)
				{
					atStop[stop].push_back({ area, true });
					continue;
				}
			}

			if (Q_abs(z - surface) <= LiftLevelTolerance)
				atStop[stop].push_back({ area, false });
		}
	}

	auto addLink = [&](CNavArea *from, CNavArea *to)
	{
		if (from == to)
			return;

		NavLiftLinkList &list = m_links[from];
		for (const NavLiftLink &link : list)
		{
			if (link.area == to)
				return;
		}

		list.push_back({ to, liftIndex });
	};

	// a ride starts or ends on the lift itself: link every platform at one
	// stop with everything at the other, both ways
	bool linked = false;
	for (int stop = 0; stop < CLift::NUM_STOPS; stop++)
	{
		int other = 1 - stop;
		for (const StopArea &platform : atStop[stop])
		{
			if (!platform.isPlatform)
				continue;

			for (const StopArea &dest : atStop[other])
			{
				// the same area can't be at both stops
				if (Q_abs(platform.area->GetCenter()->z - dest.area->GetCenter()->z) < 24.0f)
					continue;

				addLink(platform.area, dest.area);
				addLink(dest.area, platform.area);
				linked = true;
			}
		}
	}

	if (!linked)
		lift.m_entity = nullptr;
}

void CLiftManager::ClearLinks()
{
	m_links.clear();
}

void CLiftManager::OnAreaDestroyed(const CNavArea *area)
{
	m_links.erase(area);

	for (auto &it : m_links)
	{
		NavLiftLinkList &list = it.second;
		list.erase(std::remove_if(list.begin(), list.end(), [area](const NavLiftLink &link) { return link.area == area; }), list.end());
	}
}

const NavLiftLinkList *CLiftManager::GetLinks(const CNavArea *from) const
{
	if (m_links.empty())
		return nullptr;

	auto it = m_links.find(from);
	return (it == m_links.end()) ? nullptr : &it->second;
}

int CLiftManager::GetLinkLift(const CNavArea *from, const CNavArea *to) const
{
	const NavLiftLinkList *list = GetLinks(from);
	if (!list)
		return -1;

	for (const NavLiftLink &link : *list)
	{
		if (link.area == to)
			return link.lift;
	}

	return -1;
}

CLift *CLiftManager::GetLiftUnder(edict_t *pPlayer)
{
	for (CLift &lift : m_lifts)
	{
		if (lift.IsValid() && lift.IsStandingOn(pPlayer))
			return &lift;
	}

	return nullptr;
}

CLift *CLiftManager::GetLiftAtPosition(const Vector &pos, float inset)
{
	for (CLift &lift : m_lifts)
	{
		if (lift.IsValid() && lift.IsInFootprint(pos, inset))
			return &lift;
	}

	return nullptr;
}

// ---------------------------------------------------------------------------
// CTsugiBot: waiting for, calling and riding lifts
// ---------------------------------------------------------------------------

// how long we try one lift before giving up on it, and for how long
static const float LiftGiveUpTime = 30.0f;
static const float LiftAvoidTime = 60.0f;

// a button press must be within the game's use radius (64) of its center
static const float LiftButtonUseRange = 56.0f;

// Walk by a lift: never jump (the gap-jump logic would leap into an open
// shaft), and slow down close to the goal so we don't overshoot the edge
void CTsugiBot::MoveLiftStep(const Vector *pos)
{
	const float slowRange = 64.0f;
	if ((*pos - pev->origin).Make2D().IsLengthLessThan(slowRange))
		Walk();
	else
		Run();

	MoveTowardsPosition(pos, false);
}

bool CTsugiBot::IsLiftAvoided(int lift) const
{
	for (int i = 0; i < MAX_AVOIDED_LIFTS; i++)
	{
		if (m_avoidedLift[i].lift == lift && gpGlobals->time < m_avoidedLift[i].until)
			return true;
	}

	return false;
}

void CTsugiBot::AvoidLift(int lift, float duration)
{
	// reuse this lift's slot, or the one that runs out first
	int slot = 0;
	for (int i = 0; i < MAX_AVOIDED_LIFTS; i++)
	{
		if (m_avoidedLift[i].lift == lift)
		{
			slot = i;
			break;
		}

		if (m_avoidedLift[i].until < m_avoidedLift[slot].until)
			slot = i;
	}

	m_avoidedLift[slot].lift = lift;
	m_avoidedLift[slot].until = gpGlobals->time + duration;
}

void CTsugiBot::ClearLiftMovement()
{
	if (m_pathLift >= 0)
		Run();

	m_pathLift = -1;
	m_liftButton = nullptr;
}

// The point m_pathIndex heads for is the far side of a lift ride
void CTsugiBot::SetupLiftMovement()
{
	if (m_pathIndex < 1 || m_pathIndex >= m_pathLength || m_path[m_pathIndex].how != GO_LIFT)
		return;

	if (m_pathLift >= 0 && m_pathLiftIndex == m_pathIndex && m_liftRide)
		return;

	int liftIndex = TheLifts.GetLinkLift(m_path[m_pathIndex - 1].area, m_path[m_pathIndex].area);
	CLift *lift = TheLifts.GetLift(liftIndex);
	if (!lift || !lift->IsValid())
		return;

	m_pathLift = liftIndex;
	m_pathLiftIndex = m_pathIndex;
	m_liftRide = true;
	m_liftToStop = lift->GetStopAtHeight(m_path[m_pathIndex].pos.z, 9999.9f);
	m_liftFromStop = 1 - m_liftToStop;
	m_liftButton = nullptr;
	m_liftPressTimestamp = -9999.9f;

	// a new path through the same lift (we repath while we wait) keeps the clock running
	if (m_liftTimestampLift != liftIndex || gpGlobals->time - m_liftActiveTimestamp > 3.0f)
	{
		m_liftTimestamp = gpGlobals->time;
		m_liftTimestampLift = liftIndex;
	}

	m_liftActiveTimestamp = gpGlobals->time;

	PrintIfWatched("Taking the lift %s\n", m_liftToStop == CLift::UPPER ? "up" : "down");
}

// Where to stand while the lift is away: next to the shaft, on the floor we get on from
Vector CTsugiBot::ComputeLiftWaitPosition(const CLift *lift, int stop) const
{
	const CNavArea *fromArea = (m_pathLiftIndex >= 1 && m_pathLiftIndex < m_pathLength) ? m_path[m_pathLiftIndex - 1].area : m_lastKnownArea;
	Vector center = lift->GetCenter(stop);

	// already over the lift's footprint (the floor of the shaft): stay
	if (!fromArea || lift->IsInFootprint(pev->origin))
		return pev->origin;

	Vector pos;
	fromArea->GetClosestPointOnArea(&center, &pos);

	Vector2D out(pos.x - center.x, pos.y - center.y);
	if (out.IsLengthLessThan(1.0f))
		out = Vector2D(pev->origin.x - center.x, pev->origin.y - center.y);
	out.NormalizeInPlace();

	// back off until we're clear of the shaft
	const float clearance = HalfHumanWidth + 8.0f;
	for (int i = 0; i < 16 && lift->IsInFootprint(pos, -clearance); i++)
	{
		pos.x += out.x * 8.0f;
		pos.y += out.y * 8.0f;
	}

	return pos;
}

edict_t *CTsugiBot::FindLiftButton(const CLift *lift, bool onLift) const
{
	edict_t *best = nullptr;
	float bestRange = 9999999.9f;
	float feet = GetFeetZ();
	Vector eyes = pev->origin + pev->view_ofs;

	for (edict_t *pButton : lift->GetButtons())
	{
		if (!pButton || pButton->free)
			continue;

		Vector pos = (pButton->v.absmin + pButton->v.absmax) * 0.5f;

		// within reach of the floor we're on
		if (pos.z < feet - 8.0f || pos.z > feet + 100.0f)
			continue;

		float range = (pos - pev->origin).Length2D();

		if (onLift)
		{
			// on the lift, or right beside it
			if (lift->GetRangeToFootprint(pos) > 80.0f)
				continue;
		}
		else
		{
			// a short, straight walk that doesn't cross the open shaft
			if (range > 400.0f || lift->DoesSegmentCross(pev->origin, pos))
				continue;
		}

		TraceResult result;
		UTIL_TraceLine(eyes, pos, ignore_monsters, ignore_glass, edict(), &result);
		if (result.flFraction < 1.0f && result.pHit != pButton)
			continue;

		if (range < bestRange)
		{
			best = pButton;
			bestRange = range;
		}
	}

	return best;
}

bool CTsugiBot::PressLiftButton(edict_t *pButton, const CLift *stayOn)
{
	Vector pos = (pButton->v.absmin + pButton->v.absmax) * 0.5f;
	SetLookAt("Lift button", &pos, PRIORITY_HIGH, 0.5f);

	if ((pos - pev->origin).IsLengthLessThan(LiftButtonUseRange))
	{
		if (IsLookingAtPosition(&pos))
		{
			UseEnvironment();
			PrintIfWatched("Pressed the lift button\n");
			return true;
		}

		return false;
	}

	// walk up to it (into it, for buttons that are pressed by touch), staying
	// on the lift if asked to, so it doesn't leave without us
	Vector goal(pos.x, pos.y, pev->origin.z);
	if (stayOn)
		goal = stayOn->ClampToFootprint(goal, 4.0f);

	if ((goal - pev->origin).Make2D().IsLengthGreaterThan(4.0f))
		MoveLiftStep(&goal);

	return false;
}

void CTsugiBot::WaitForLift(CLift *lift, int stop)
{
	int liftStop = lift->GetCurrentStop();

	// call it with a button, if one fires it and it's resting at the other floor
	if (lift->NeedsTrigger() && liftStop >= 0 && liftStop != stop && gpGlobals->time - m_liftPressTimestamp > 6.0f)
	{
		if (!m_liftButton)
		{
			m_liftButton = FindLiftButton(lift, false);
			m_liftButtonTimestamp = gpGlobals->time;
		}

		if (m_liftButton)
		{
			if (PressLiftButton(m_liftButton) || gpGlobals->time - m_liftButtonTimestamp > 6.0f)
			{
				// pressed (or couldn't get to it): give the lift time to come
				m_liftPressTimestamp = gpGlobals->time;
				m_liftButton = nullptr;
			}

			return;
		}
	}

	// stand by the shaft and watch for the lift
	Vector waitPos = ComputeLiftWaitPosition(lift, stop);
	if ((waitPos - pev->origin).Make2D().IsLengthGreaterThan(16.0f))
		MoveLiftStep(&waitPos);

	Vector center = lift->GetCenter();
	center.z += HalfHumanHeight;
	SetLookAt("Waiting for the lift", &center, PRIORITY_LOW, 0.5f);
}

void CTsugiBot::SendLift(CLift *lift)
{
	Vector center = lift->GetCenter();
	bool atCenter = !(center - pev->origin).Make2D().IsLengthGreaterThan(24.0f);

	// a button we're on our way to: try to reach it from the lift first, and
	// only step off for it when we can't
	if (m_liftButton)
	{
		bool stayOn = gpGlobals->time - m_liftButtonTimestamp < 3.0f;
		if (PressLiftButton(m_liftButton, stayOn ? lift : nullptr) || gpGlobals->time - m_liftButtonTimestamp > 8.0f)
		{
			m_liftPressTimestamp = gpGlobals->time;
			m_liftButton = nullptr;
		}
		return;
	}

	if (!atCenter)
		MoveLiftStep(&center);

	// give the last press a moment to work
	const float pressInterval = 3.0f;
	if (gpGlobals->time - m_liftPressTimestamp < pressInterval)
		return;

	if (lift->NeedsTrigger())
	{
		m_liftButton = FindLiftButton(lift, true);
		m_liftButtonTimestamp = gpGlobals->time;

		// no button for us: someone else may still send it, until we give up
		if (!m_liftButton)
			m_liftPressTimestamp = gpGlobals->time;
		return;
	}

	// a plat rises by itself when we stand on it
	if (lift->IsPlat())
		return;

	// an unnamed door lift moves when touched or used: hop on it, or use it
	if (lift->IsUseOnly())
	{
		Vector floor = center + Vector(BotCOS(pev->v_angle.y) * 32.0f, BotSIN(pev->v_angle.y) * 32.0f, 0.0f);
		SetLookAt("Lift floor", &floor, PRIORITY_HIGH, 0.5f);
		if (IsLookingAtPosition(&floor))
		{
			UseEnvironment();
			m_liftPressTimestamp = gpGlobals->time;
		}
	}
	else if (atCenter)
	{
		Jump(MUST_JUMP);
		m_liftPressTimestamp = gpGlobals->time;
	}
}

bool CTsugiBot::UpdateLiftMovement()
{
	if (m_liftButton && m_liftButton->free)
		m_liftButton = nullptr;

	// carried by a lift (planned or not): don't give up on the path while it moves
	CLift *under = TheLifts.GetLiftUnder(edict());
	if (under && under->IsMoving())
	{
		m_areaEnteredTimestamp = gpGlobals->time;
		ResetStuckMonitor();
	}

	if (m_pathLength == 0)
	{
		ClearLiftMovement();
		return false;
	}

	if (m_pathLift < 0)
	{
		// don't walk into an empty shaft: if the next point of our path is over a
		// lift that isn't there, with nothing else under it, wait for the lift
		if (m_pathIndex < 1 || m_pathIndex >= m_pathLength || m_path[m_pathIndex].how == GO_LIFT || IsUsingLadder())
			return false;

		const Vector &next = m_path[m_pathIndex].pos;
		CLift *lift = TheLifts.GetLiftAtPosition(next, 0.0f);
		if (!lift || lift->IsStandingOn(edict()))
			return false;

		if (!lift->IsMoving() && Q_abs(lift->GetSurfaceZ() - next.z) < StepHeight)
			return false;

		// something else to stand on (the bottom of the shaft under a raised lift)
		float ground;
		Vector probe(next.x, next.y, next.z + HalfHumanHeight);
		if (!lift->IsMoving() && GetGroundHeight(&probe, &ground) && ground > next.z - StepHeight)
			return false;

		int stop = lift->GetStopAtHeight(next.z, 9999.9f);
		if (stop < 0)
			return false;

		int liftIndex = 0;
		while (TheLifts.GetLift(liftIndex) != lift)
			liftIndex++;

		if (IsLiftAvoided(liftIndex))
			return false;

		m_pathLift = liftIndex;
		m_pathLiftIndex = m_pathIndex;
		m_liftRide = false;
		m_liftFromStop = m_liftToStop = stop;
		m_liftButton = nullptr;
		m_liftPressTimestamp = -9999.9f;

		if (m_liftTimestampLift != liftIndex || gpGlobals->time - m_liftActiveTimestamp > 3.0f)
		{
			m_liftTimestamp = gpGlobals->time;
			m_liftTimestampLift = liftIndex;
		}

		PrintIfWatched("Waiting for the lift\n");
	}

	CLift *lift = TheLifts.GetLift(m_pathLift);
	if (!lift || !lift->IsValid() || m_pathLiftIndex >= m_pathLength)
	{
		ClearLiftMovement();
		return false;
	}

	// we're handling it: no "stuck", no giving up on the path
	m_areaEnteredTimestamp = gpGlobals->time;
	m_liftActiveTimestamp = gpGlobals->time;
	ResetStuckMonitor();
	StandUp();

	if (gpGlobals->time - m_liftTimestamp > LiftGiveUpTime)
	{
		PrintIfWatched("Giving up on the lift\n");
		AvoidLift(m_pathLift, LiftAvoidTime);
		ClearLiftMovement();
		DestroyPath();
		return false;
	}

	bool onLift = lift->IsStandingOn(edict());
	int stop = lift->GetCurrentStop();

	// only waiting for it to come to our floor
	if (!m_liftRide)
	{
		if (onLift || stop == m_liftFromStop)
		{
			ClearLiftMovement();
			return false;
		}

		WaitForLift(lift, m_liftFromStop);
		return true;
	}

	m_lookAheadAngle = UTIL_VecToYaw(m_path[m_pathLiftIndex].pos - pev->origin);

	if (onLift)
	{
		// arrived: step off towards the next area
		if (stop == m_liftToStop)
		{
			Vector exitPos = m_path[m_pathLiftIndex].pos;

			// the next area is the lift's own floor here: the ride is over
			if (lift->IsInFootprint(exitPos, -HalfHumanWidth))
			{
				PrintIfWatched("Got off the lift\n");
				ClearLiftMovement();
				return false;
			}

			MoveLiftStep(&exitPos);
			return true;
		}

		// riding: stay in the middle
		if (stop < 0)
		{
			Vector center = lift->GetCenter();
			if ((center - pev->origin).Make2D().IsLengthGreaterThan(24.0f))
				MoveLiftStep(&center);
			return true;
		}

		// it's at the stop we got on at: send it on its way
		SendLift(lift);
		return true;
	}

	// got off at the far floor: the ride is over
	if (Q_abs(GetFeetZ() - lift->GetStopSurfaceZ(m_liftToStop)) < StepHeight + 2.0f)
	{
		PrintIfWatched("Got off the lift\n");
		ClearLiftMovement();
		return false;
	}

	// on our way to a button for it
	if (m_liftButton && stop == m_liftFromStop)
	{
		SendLift(lift);
		return true;
	}

	// it's here: get on
	if (stop == m_liftFromStop && !m_liftButton)
	{
		Vector center = lift->GetCenter();
		MoveLiftStep(&center);
		return true;
	}

	WaitForLift(lift, m_liftFromStop);
	return true;
}
