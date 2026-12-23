// tsugibot_door.h - doors that never open.
//
// The nav mesh generator walks straight through doors (WALK_THRU_DOORS), so
// a room behind a door nothing can open (Crossfire's unused room, say) is
// part of the mesh like any other. Bots would plan paths through it, pick
// it to hunt, hide or fetch items in, and stall against the door.
//
// CDoorManager reads the map's key values while it spawns, so it knows every
// name any entity fires or refers to. When the mesh loads it sorts the
// func_door / func_door_rotating entities: a door is "sealed" only when it
// has a name nothing refers to, can't be touched or used open, isn't
// damageable and doesn't start open. Anything less clear counts as openable,
// so a door is never blocked by mistake.
//
// The nav links that cross a sealed door are blocked in memory (the .nav
// file is never touched), and the areas they cut off from every spawn point
// are marked sealed off, so hunting, hiding and scavenging skip them. Doors
// are checked every few seconds: one that moves after all (a plugin opened
// it, or something we didn't understand did) is unblocked for the rest of
// the map.
//
// Use-only and button doors are opened by the bots themselves (see
// CTsugiBot::UpdateDoorMovement): with +use on the door, or by walking to a
// button that fires it, when that button is in sight or close by. The links
// through those doors are remembered too, so a bot that couldn't open one
// plans around it for a while.

#pragma once

#include <map>
#include <set>
#include <string>
#include <vector>

class CNavArea;

class CDoor
{
public:
	enum Kind
	{
		SEALED,			// named, nothing refers to its name: never opens
		TOUCH,			// unnamed: opens when walked into
		USE_ONLY,		// "use only" flag: opens with +use
		BUTTON,			// fired by a func_button / func_rot_button (directly or through a relay)
		TRIGGERED,		// its name is fired or referred to by something else
		DAMAGEABLE,		// can be shot (unclear: counted as openable)
		STARTS_OPEN,	// starts open
		NUM_KINDS
	};

	edict_t *GetEntity() const { return m_entity; }
	Kind GetKind() const { return m_kind; }
	bool IsBlocking() const { return m_kind == SEALED && !m_opened; }
	const std::vector<edict_t *> &GetButtons() const { return m_buttons; }

	bool IsBotOpened() const { return m_kind == USE_ONLY || m_kind == BUTTON; }	// a bot can open it, but not by walking into it
	bool IsShut() const { return !HasMoved(); }
	bool IsMoving() const;
	Vector GetClosestPoint(const Vector &pos) const;							// on its box, when closed

	static const char *KindName(Kind kind);

private:
	friend class CDoorManager;

	bool HasMoved() const;

	edict_t *m_entity;
	int m_serialNumber;
	Kind m_kind;
	bool m_opened;						// a sealed door that moved after all
	Vector m_closedOrigin;
	Vector m_closedAngles;
	Vector m_absmin, m_absmax;			// where it blocks, when closed
	std::vector<edict_t *> m_buttons;	// for BUTTON doors (directly or through a relay)
};

class CDoorManager
{
public:
	void OnMapStart();													// forget the previous map
	void OnKeyValue(edict_t *pEntity, const char *className, const char *key, const char *value);

	void Build();														// sort the doors and block the links through the sealed ones
	void Update();														// every few seconds: unblock doors that moved
	void Clear();														// the nav mesh is going away
	void OnAreaDestroyed(const CNavArea *area);

	bool IsLinkBlocked(const CNavArea *from, const CNavArea *to) const;
	bool IsSealedOff(const CNavArea *area) const;

	const std::vector<int> *GetLinkDoors(const CNavArea *from, const CNavArea *to) const;	// use-only and button doors on this link, or null
	int FindDoorOnWalk(const Vector &a, const Vector &b, float *fraction = nullptr) const;	// first such door, shut or moving, on a straight walk (floor positions), or -1

	int GetDoorCount() const { return (int)m_doors.size(); }
	const CDoor *GetDoor(int index) const { return (index >= 0 && index < (int)m_doors.size()) ? &m_doors[index] : nullptr; }
	int GetBlockedLinkCount() const { return (int)m_blocked.size(); }
	int GetSealedOffCount() const { return (int)m_sealedOff.size(); }

private:
	void Classify();
	void FindButtons(CDoor &door) const;
	bool IsReferenced(const char *name, int self) const;
	void BlockLinks();
	void ComputeSealedOff();

	std::vector<CDoor> m_doors;
	bool m_classified = false;
	float m_nextCheckTime = 0.0f;

	// every name used by the map's entities (targets, killtargets, masters,
	// multi_manager keys, any other key value) -> the entities using it
	std::map<std::string, std::vector<int>> m_references;

	struct Link
	{
		const CNavArea *from, *to;
		bool operator<(const Link &other) const { return from < other.from || (from == other.from && to < other.to); }
	};
	std::map<Link, int> m_blocked;				// blocked link -> the door blocking it
	std::map<Link, std::vector<int>> m_doorLinks;	// link -> the use-only and button doors on it
	std::set<const CNavArea *> m_sealedOff;		// areas no spawn point reaches any more
};

extern CDoorManager TheDoors;
