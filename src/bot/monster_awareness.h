// monster_awareness.h - lets bots see, hear and fight monsters (FL_MONSTER
// entities), not just players.
//
// Whether a monster is hostile is decided in one of two ways:
//
//  * Safe logic, used in every load mode. It reads only edict fields and
//    never calls into the game DLL: a live monster is hostile once it has
//    seen the bot (the bot is inside its view cone with a clear line from
//    its eyes) or has hurt a player. A short classname table names friendly
//    monsters (scientists, security guards, ...) and harmless ambient ones
//    (cockroaches, the G-Man, ...). Those only turn hostile by hurting a
//    player.
//
//  * The game's own answer, only when AMX Mod X loaded TsugiBot as a module
//    and its gamedata knows this mod. The monster's IRelationship() is then
//    called with the bot through its vtable slot, read from AMXX's
//    "common.games" gamedata ("irelationship"). If only "classify" is
//    known, the monster's class is looked up in the stock Half-Life
//    relationship table instead. Damage still makes a monster hostile.

#ifndef MONSTER_AWARENESS_H
#define MONSTER_AWARENESS_H

enum MonsterDisposition
{
	MONSTER_NEUTRAL = 0,	// ignore it
	MONSTER_FRIENDLY,		// don't shoot it, don't shoot through it
	MONSTER_HOSTILE,		// an enemy
};

// FL_MONSTER entity that isn't a client
inline bool IsMonsterEdict(const edict_t *pEdict)
{
	return pEdict && !pEdict->free && (pEdict->v.flags & FL_MONSTER) && !(pEdict->v.flags & (FL_CLIENT | FL_FAKECLIENT));
}

bool IsMonsterAlive(const edict_t *pEdict);

// player or monster, alive
bool IsCombatantAlive(const edict_t *pEdict);

// the point to aim at / measure from: the origin for players (it is their
// center), the bounding box center for monsters (their origin is at the feet)
Vector CombatantCenter(const edict_t *pEdict);

// where the player or monster is facing (view angles for players, body
// angles for monsters)
Vector CombatantFacingAngles(const edict_t *pEdict);

// ---------------------------------------------------------------------------
// Live monster list, refreshed by the manager every few frames
// ---------------------------------------------------------------------------
void Monsters_ServerActivate();
void Monsters_ServerDeactivate();
void Monsters_Update();
int Monsters_Count();
edict_t *Monsters_Get(int i);

// a monster hurt a player (bot or human)
void Monsters_OnPlayerHurt(edict_t *pMonster, edict_t *pVictim);

// What pMonster is to pBot. With canLook, the safe logic may trace a line
// to check whether the monster has spotted the bot; without it, only what
// is already known counts.
MonsterDisposition Monster_GetDisposition(edict_t *pMonster, edict_t *pBot, bool canLook = true);

inline bool Monster_IsHostile(edict_t *pMonster, edict_t *pBot, bool canLook = true)
{
	return Monster_GetDisposition(pMonster, pBot, canLook) == MONSTER_HOSTILE;
}

// ---------------------------------------------------------------------------
// Game-DLL relationship (AMX Mod X module mode only)
// ---------------------------------------------------------------------------

// Vtable slots from AMXX's gamedata; -1 when unknown. "base" is the
// vtable pointer's offset inside the entity's private data.
void Monsters_EnableGameRelationship(int vtableBase, int irelationshipSlot, int classifySlot);
void Monsters_DisableGameRelationship();

// "IRelationship", "Classify" or "safe logic": for status output
const char *Monsters_RelationshipSource();

#endif // MONSTER_AWARENESS_H
