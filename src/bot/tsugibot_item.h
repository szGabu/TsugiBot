// tsugibot_item.h - the map's items and wall chargers, and how to reach them.
//
// When the mesh loads, CItemManager lists every item spot of the map and
// pairs it with the nav area a bot can pick it up from: close enough
// sideways to touch it, and no higher than a jump-crouch. An item with no
// such area (or only one behind a door that never opens) is unreachable, and
// bots don't go for it. The pairing lives in memory only: the .nav file is
// never touched.
//
// Spots are places, not entities: a weapon that was picked up comes back as a
// new entity in the same place. They also are what bots remember (see
// ScavengeState). Things that aren't part of the map, like the weapon box of
// a dead player, have no spot and are paired when a bot first looks at them.

#pragma once

#include <map>
#include <string>
#include <vector>

class CNavArea;

// Where to stand to collect an item or use a wall charger
struct ItemAccess
{
	CNavArea *area;			// null = out of reach
	Vector pos;				// the point of the area nearest to it
	float recheckTime;		// out of reach: look again then (a crate broke, a door opened)
};

class CItemManager
{
public:
	void Build();											// list the map's items and pair them with the mesh
	void Clear();											// the nav mesh is going away
	void OnAreaDestroyed(const CNavArea *area);

	static bool IsItem(const edict_t *pEntity);				// something bots may collect, or a wall charger
	static bool IsCharger(const edict_t *pEntity);

	const std::vector<edict_t *> &GetItems();				// every item entity there is now, picked up ones included
	int GetSpot(const edict_t *pEntity) const;				// index of the map's item spot this entity is at, -1 = none
	const ItemAccess *GetAccess(edict_t *pEntity);			// where to collect it from, null = out of reach

	int GetSpotCount() const { return (int)m_spots.size(); }
	int GetGeneration() const { return m_generation; }		// changes when the spots are listed again

private:
	struct Spot
	{
		std::string className;
		Vector pos;
		ItemAccess access;
	};

	struct Loose
	{
		int serialNumber;
		Vector pos;
		ItemAccess access;
	};

	static void FindAccess(const Vector &pos, const edict_t *pCharger, ItemAccess *access);

	std::vector<Spot> m_spots;
	std::map<int, Loose> m_loose;			// entity index -> access, for entities at no spot
	std::vector<edict_t *> m_items;
	float m_itemsTime = -1.0f;
	int m_generation = 0;
};

extern CItemManager TheItems;
