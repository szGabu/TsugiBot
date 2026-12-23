// tsugibot_item.cpp - listing the map's items and pairing them with the nav
// areas they can be collected from. See tsugibot_item.h.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"

#include <algorithm>

CItemManager TheItems;

// items are touched through their box (dlls/items.cpp: 16 units to each side,
// 16 up; weapons use a larger one)
static const float ItemHalfWidth = 16.0f;

// the mesh ends up to a generation step short of where a player can stand
static const float MeshEdgeGap = GenerationStepSize;

// how far from a charger's bounds a bot may stand, sideways, to use it (the
// player's use radius is 64, measured from the middle of the body)
static const float ChargerReach = 56.0f;

// how often out of reach items are looked at again
static const float AccessRecheckInterval = 10.0f;

// an entity this close to a spot of its class is at that spot
static const float SpotTolerance = 16.0f;

void NavItem_OnAreaDestroyed(const CNavArea *area)
{
	if (area)
		TheItems.OnAreaDestroyed(area);
	else
		TheItems.Clear();
}

bool CItemManager::IsCharger(const edict_t *pEntity)
{
	const char *className = STRING(pEntity->v.classname);
	return !Q_strcmp(className, "func_recharge") || !Q_strcmp(className, "func_healthcharger");
}

bool CItemManager::IsItem(const edict_t *pEntity)
{
	if (!pEntity || pEntity->free || FStringNull(pEntity->v.classname))
		return false;

	const char *className = STRING(pEntity->v.classname);
	return !Q_strncmp(className, "weapon_", 7)
		|| !Q_strncmp(className, "ammo_", 5)
		|| !Q_strcmp(className, "item_battery")
		|| !Q_strcmp(className, "item_healthkit")
		|| !Q_strcmp(className, "item_longjump")
		|| !Q_strcmp(className, "weaponbox")
		|| IsCharger(pEntity);
}

// Every bot asks for the list, so keep it for a moment
const std::vector<edict_t *> &CItemManager::GetItems()
{
	const float refreshInterval = 0.25f;
	if (m_itemsTime >= 0.0f && gpGlobals->time >= m_itemsTime && gpGlobals->time < m_itemsTime + refreshInterval)
		return m_items;

	m_itemsTime = gpGlobals->time;
	m_items.clear();

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEntity = INDEXENT(i);

		// carried weapons are entities too: they have an owner
		if (IsItem(pEntity) && !pEntity->v.owner)
			m_items.push_back(pEntity);
	}

	return m_items;
}

int CItemManager::GetSpot(const edict_t *pEntity) const
{
	const char *className = STRING(pEntity->v.classname);
	Vector pos = UTIL_ComputeOrigin(const_cast<edict_t *>(pEntity));

	for (int i = 0; i < (int)m_spots.size(); i++)
	{
		const Spot &spot = m_spots[i];
		if (Q_abs(spot.pos.x - pos.x) <= SpotTolerance && Q_abs(spot.pos.y - pos.y) <= SpotTolerance
			&& Q_abs(spot.pos.z - pos.z) <= SpotTolerance && spot.className == className)
			return i;
	}

	return -1;
}

// Distance between two ranges, 0 when they overlap
static float RangeGap(float lo1, float hi1, float lo2, float hi2)
{
	return Q_max(0.0f, Q_max(lo1 - hi2, lo2 - hi1));
}

static bool IsClear(const Vector &from, const Vector &to, const edict_t *pTarget)
{
	TraceResult result;
	UTIL_TraceLine(from, to, ignore_monsters, dont_ignore_glass, nullptr, &result);
	return (result.flFraction == 1.0f && !result.fStartSolid) || (pTarget && result.pHit == pTarget);
}

// Can a player standing at 'stand' (on the ground) get at the item?
static bool CanCollectFrom(const Vector &stand, const Vector &pos, const Vector &mins, const Vector &maxs, const edict_t *pCharger)
{
	const Vector waist = stand + Vector(0, 0, HalfHumanHeight);

	if (pCharger)
		return IsClear(waist, pos, pCharger);

	// a little above the item (or at our waist, if that's higher): first up,
	// then across. Shelves, windows and fences between us end it here.
	Vector above = pos + Vector(0, 0, 8.0f);
	Vector reach(stand.x, stand.y, Q_max(waist.z, above.z + 8.0f));
	if (!IsClear(waist, reach, nullptr) || !IsClear(reach, Vector(pos.x, pos.y, reach.z), nullptr)
		|| !IsClear(Vector(pos.x, pos.y, reach.z), above, nullptr))
		return false;

	// off the edge of the mesh: there must be ground to take the last steps on
	Vector touch;
	touch.x = Q_clamp(stand.x, mins.x - HalfHumanWidth, maxs.x + HalfHumanWidth);
	touch.y = Q_clamp(stand.y, mins.y - HalfHumanWidth, maxs.y + HalfHumanWidth);
	touch.z = reach.z;
	if (touch.x == stand.x && touch.y == stand.y)
		return true;

	TraceResult result;
	UTIL_TraceLine(touch, Vector(touch.x, touch.y, stand.z - StepHeight - 1.0f), ignore_monsters, dont_ignore_glass, nullptr, &result);
	return result.flFraction < 1.0f && !result.fStartSolid;
}

// Find the nav area to collect something from: the one that takes the least
// stretching and jumping, out of those close enough to touch it.
void CItemManager::FindAccess(const Vector &pos, const edict_t *pCharger, ItemAccess *access)
{
	const Vector size(ItemHalfWidth, ItemHalfWidth, 0.0f);
	const Vector mins = pCharger ? pCharger->v.absmin : pos - size;
	const Vector maxs = pCharger ? pCharger->v.absmax : pos + size;

	access->area = nullptr;
	access->pos = pos;
	access->recheckTime = gpGlobals->time + AccessRecheckInterval;

	struct Candidate
	{
		CNavArea *area;
		Vector pos;
		float cost;
	};
	std::vector<Candidate> candidates;

	const float reach = pCharger ? ChargerReach : HalfHumanWidth + MeshEdgeGap;

	for (CNavArea *area : TheNavAreaList)
	{
		const Extent *extent = area->GetExtent();
		float gapX = RangeGap(extent->lo.x, extent->hi.x, mins.x, maxs.x);
		float gapY = RangeGap(extent->lo.y, extent->hi.y, mins.y, maxs.y);
		if (gapX > reach || gapY > reach)
			continue;

		Candidate candidate;
		candidate.area = area;
		area->GetClosestPointOnArea(&pos, &candidate.pos);
		candidate.cost = gapX + gapY;

		if (pCharger)
		{
			// the use search measures from the middle of the body to the bounds
			float middle = candidate.pos.z + HalfHumanHeight;
			if (RangeGap(middle, middle, mins.z, maxs.z) > HalfHumanHeight)
				continue;
		}
		else
		{
			float height = pos.z - candidate.pos.z;
			if (height < -StepHeight || height > JumpCrouchHeight)
				continue;

			// rather walk than jump
			if (height > StepHeight)
				candidate.cost += height;
		}

		if (NavDoor_IsSealedOff(area))
			continue;

		candidates.push_back(candidate);
	}

	std::sort(candidates.begin(), candidates.end(), [](const Candidate &a, const Candidate &b) { return a.cost < b.cost; });

	for (const Candidate &candidate : candidates)
	{
		if (CanCollectFrom(candidate.pos, pos, mins, maxs, pCharger))
		{
			access->area = candidate.area;
			access->pos = candidate.pos;
			return;
		}
	}
}

const ItemAccess *CItemManager::GetAccess(edict_t *pEntity)
{
	const edict_t *pCharger = IsCharger(pEntity) ? pEntity : nullptr;
	const Vector pos = UTIL_ComputeOrigin(pEntity);

	ItemAccess *access;
	bool isKnown;

	int spot = GetSpot(pEntity);
	if (spot >= 0)
	{
		access = &m_spots[spot].access;
		isKnown = true;
	}
	else
	{
		int index = ENTINDEX(pEntity);
		auto it = m_loose.find(index);

		// not the entity we knew by this index, or it moved (a box still falling)
		const float movedDistance = 1.0f;
		isKnown = it != m_loose.end() && it->second.serialNumber == pEntity->serialnumber
			&& !(it->second.pos - pos).IsLengthGreaterThan(movedDistance);

		Loose &loose = m_loose[index];
		loose.serialNumber = pEntity->serialnumber;
		loose.pos = pos;
		access = &loose.access;
	}

	if (!isKnown || (!access->area && gpGlobals->time >= access->recheckTime))
		FindAccess(pos, pCharger, access);

	return access->area ? access : nullptr;
}

void CItemManager::Build()
{
	Clear();

	if (TheNavAreaList.empty())
		return;

	int unreachable = 0;
	for (edict_t *pEntity : GetItems())
	{
		// left behind by a player, not part of the map
		if (!Q_strcmp(STRING(pEntity->v.classname), "weaponbox"))
			continue;

		Spot spot;
		spot.className = STRING(pEntity->v.classname);
		spot.pos = UTIL_ComputeOrigin(pEntity);
		const edict_t *pCharger = IsCharger(pEntity) ? pEntity : nullptr;
		if (!pCharger)
		{
			// at map load weapons are still falling to the floor
			TraceResult result;
			UTIL_TraceLine(spot.pos + Vector(0, 0, 1), spot.pos - Vector(0, 0, 4096), ignore_monsters, pEntity, &result);
			if (!result.fStartSolid && result.flFraction < 1.0f)
				spot.pos = result.vecEndPos;
		}

		FindAccess(spot.pos, pCharger, &spot.access);
		if (!spot.access.area)
		{
			unreachable++;
			if (cv_bot_debug.value > 0.0f)
				CONSOLE_ECHO("[TSUGIBOT] Out of reach: %s at (%.0f, %.0f, %.0f).\n", spot.className.c_str(), spot.pos.x, spot.pos.y, spot.pos.z);
		}

		m_spots.push_back(spot);
	}

	if (!m_spots.empty())
		CONSOLE_ECHO("[TSUGIBOT] Found %d item(s) and wall charger(s) on '%s': %d out of reach.\n",
			(int)m_spots.size(), STRING(gpGlobals->mapname), unreachable);
}

void CItemManager::Clear()
{
	m_spots.clear();
	m_loose.clear();
	m_items.clear();
	m_itemsTime = -1.0f;
	m_generation++;
}

// The mesh was edited: pair again what this area gave access to
void CItemManager::OnAreaDestroyed(const CNavArea *area)
{
	auto forget = [&](ItemAccess &access)
	{
		if (access.area == area)
		{
			access.area = nullptr;
			access.recheckTime = gpGlobals->time;
		}
	};

	for (Spot &spot : m_spots)
		forget(spot.access);

	for (auto &loose : m_loose)
		forget(loose.second.access);
}
