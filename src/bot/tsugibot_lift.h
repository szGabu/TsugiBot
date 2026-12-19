// tsugibot_lift.h - lifts (elevators) and the buttons that call them.
//
// Half-Life elevators are func_door (moving up or down) and func_plat brush
// entities. The nav mesh generator only sees a lift where it was when the
// map started, so nothing in the mesh connects its two floors. CLiftManager
// finds the lifts when the mesh loads, works out their two stops from the
// same math the game uses, and links the nav areas at one stop to the areas
// at the other (NavLiftLink, traversed as GO_LIFT). It also finds the
// func_button / func_rot_button entities that fire each lift, directly or
// through a trigger_relay or multi_manager, so bots can call the lift and
// send it on its way.

#pragma once

#include <map>
#include <string>
#include <vector>

class CNavArea;

class CLift
{
public:
	enum { LOWER = 0, UPPER = 1, NUM_STOPS = 2 };

	edict_t *GetEntity() const { return m_entity; }
	bool IsValid() const;

	float GetSurfaceZ() const;									// height of the lift's floor right now
	float GetStopSurfaceZ(int stop) const { return m_stopZ[stop] + m_surfaceOffset; }	// height of the floor at a stop
	int GetCurrentStop() const;									// stop the lift is resting at, or -1 if it is moving or in between
	bool IsMoving() const;
	Vector GetCenter(int stop) const;							// middle of the lift's floor at a stop
	Vector GetCenter() const;									// middle of the lift's floor right now

	bool IsInFootprint(const Vector &pos, float inset = 0.0f) const;	// is 'pos' over the lift (2D), 'inset' units in from its edges
	bool IsStandingOn(edict_t *pPlayer) const;					// is this player standing on the lift
	bool DoesSegmentCross(const Vector &from, const Vector &to) const;	// does the 2D segment pass over the lift
	float GetRangeToFootprint(const Vector &pos) const;			// 2D distance from 'pos' to the lift (0 when over it)
	Vector ClampToFootprint(const Vector &pos, float inset) const;	// nearest point over the lift, 'inset' units in from its edges

	bool NeedsTrigger() const { return m_needsTrigger; }		// only moves when something fires it (it has a name)
	bool IsPlat() const { return m_isPlat; }					// func_plat: rises on its own when stood on
	bool IsUseOnly() const { return m_isUseOnly; }				// func_door with "use only": +use on the lift moves it
	const std::vector<edict_t *> &GetButtons() const { return m_buttons; }

	int GetStopAtHeight(float z, float tolerance) const;		// the stop whose floor is within 'tolerance' of 'z', or -1

private:
	friend class CLiftManager;

	edict_t *m_entity;
	int m_serialNumber;
	bool m_isPlat;
	bool m_isUseOnly;
	bool m_needsTrigger;
	float m_stopZ[NUM_STOPS];			// entity origin z at each stop
	float m_surfaceOffset;				// top of the lift's floor, relative to its origin
	float m_thickness;
	Vector2D m_lo, m_hi;				// 2D footprint
	std::vector<edict_t *> m_buttons;	// buttons that fire this lift
};

class CLiftManager
{
public:
	void OnMapStart();												// forget the previous map's key values
	void OnKeyValue(edict_t *pEntity, const char *className, const char *key, const char *value);

	void Build();													// find the lifts and link their stops in the nav mesh
	void ClearLinks();												// the nav mesh is going away
	void OnAreaDestroyed(const CNavArea *area);

	int GetLiftCount() const { return (int)m_lifts.size(); }
	CLift *GetLift(int index) { return (index >= 0 && index < (int)m_lifts.size()) ? &m_lifts[index] : nullptr; }

	const NavLiftLinkList *GetLinks(const CNavArea *from) const;
	int GetLinkLift(const CNavArea *from, const CNavArea *to) const;	// index of the lift linking the two areas, or -1

	CLift *GetLiftUnder(edict_t *pPlayer);							// the lift a player is standing on, if any
	CLift *GetLiftAtPosition(const Vector &pos, float inset);		// the lift whose footprint holds 'pos', if any

private:
	void FindButtons(CLift &lift);
	void LinkStops(int liftIndex);

	std::vector<CLift> m_lifts;
	std::map<const CNavArea *, NavLiftLinkList> m_links;

	// key values the game keeps private: func_door "lip", func_plat "height",
	// and multi_manager targets, by entity index
	std::map<int, std::map<std::string, std::string>> m_keyValues;
};

extern CLiftManager TheLifts;
