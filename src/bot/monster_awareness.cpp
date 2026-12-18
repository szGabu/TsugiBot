// monster_awareness.cpp - see monster_awareness.h.

#include "tsugibot_common.h"
#include "bot/monster_awareness.h"
#include <studio.h>

// ---------------------------------------------------------------------------
// Entity helpers
// ---------------------------------------------------------------------------
bool IsMonsterProjectile(const edict_t *pEdict)
{
	const char *classname = STRING(pEdict->v.classname);
	if (classname && !Q_stricmp(classname, "hornet"))
		return true;

	// any mod's version of it: fired by something, small, and flying or
	// bouncing instead of walking. A snark counts only until its first
	// bounce (the game clears its owner then), a monstermaker's flying
	// spawns are too big, a gonarch's baby headcrabs walk.
	switch (pEdict->v.movetype)
	{
	case MOVETYPE_FLY:
	case MOVETYPE_FLYMISSILE:
	case MOVETYPE_TOSS:
	case MOVETYPE_BOUNCE:
	case MOVETYPE_BOUNCEMISSILE:
		break;
	default:
		return false;
	}

	if (FNullEnt(pEdict->v.owner))
		return false;

	const float maxProjectileSize = 16.0f;
	Vector size = pEdict->v.maxs - pEdict->v.mins;
	return size.x <= maxProjectileSize && size.y <= maxProjectileSize && size.z <= maxProjectileSize;
}

bool IsMonsterAlive(const edict_t *pEdict)
{
	if (!IsMonsterEdict(pEdict) || !IsValidEdict(pEdict))
		return false;

	const entvars_t &v = pEdict->v;

	if (v.deadflag != DEAD_NO || v.health <= 0.0f || v.takedamage == DAMAGE_NO)
		return false;

	if (v.solid == SOLID_NOT || (v.effects & EF_NODRAW))
		return false;

	return true;
}

bool IsCombatantAlive(const edict_t *pEdict)
{
	if (!pEdict)
		return false;

	if (pEdict->v.flags & (FL_CLIENT | FL_FAKECLIENT))
		return IsPlayerAlive(pEdict);

	return IsMonsterAlive(pEdict);
}

// The sequence bounding box of a studio model, relative to its origin.
// False for anything that isn't a sane .mdl.
static bool GetSequenceBox(const edict_t *pEdict, Vector *mins, Vector *maxs)
{
	// GetModelPtr() is only safe on studio models: the engine aborts on a
	// brush model, and sprites have no sequences
	const char *model = STRING(pEdict->v.model);
	if (!pEdict->v.modelindex || !model)
		return false;

	size_t len = Q_strlen(model);
	if (len < 4 || Q_stricmp(model + len - 4, ".mdl"))
		return false;

	const studiohdr_t *hdr = (const studiohdr_t *)GET_MODEL_PTR(const_cast<edict_t *>(pEdict));
	if (!hdr)
		return false;

	const int studioId = (('T' << 24) + ('S' << 16) + ('D' << 8) + 'I');
	const int studioVersion = 10;
	if (hdr->id != studioId || hdr->version != studioVersion || hdr->numseq <= 0 || hdr->seqindex <= 0)
		return false;

	int seq = pEdict->v.sequence;
	if (seq < 0 || seq >= hdr->numseq)
		seq = 0;

	const mstudioseqdesc_t *desc = reinterpret_cast<const mstudioseqdesc_t *>(reinterpret_cast<const byte *>(hdr) + hdr->seqindex) + seq;

	float scale = (pEdict->v.scale > 0.0f) ? pEdict->v.scale : 1.0f;
	*mins = Vector(desc->bbmin[0], desc->bbmin[1], desc->bbmin[2]) * scale;
	*maxs = Vector(desc->bbmax[0], desc->bbmax[1], desc->bbmax[2]) * scale;

	// an empty or absurd box (a broken or compiled-wrong model): use the hull
	const float minSize = 2.0f, maxSize = 1024.0f;
	for (int i = 0; i < 3; i++)
	{
		float size = (*maxs)[i] - (*mins)[i];
		if (size < minSize || size > maxSize)
			return false;
	}

	return true;
}

void MonsterBodyBounds(const edict_t *pEdict, Vector *mins, Vector *maxs)
{
	Vector lo, hi;
	if (!GetSequenceBox(pEdict, &lo, &hi))
	{
		*mins = pEdict->v.absmin;
		*maxs = pEdict->v.absmax;
		return;
	}

	// turn the box by the monster's yaw (models are drawn with it; pitch and
	// roll are left out, monsters seldom use them) and keep the box around it
	float yaw = Q_deg2rad(pEdict->v.angles.y);
	float c = Q_cos(yaw), s = Q_sin(yaw);

	Vector2D cornerMin(9999999.0f, 9999999.0f), cornerMax(-9999999.0f, -9999999.0f);
	for (int i = 0; i < 4; i++)
	{
		float x = (i & 1) ? hi.x : lo.x;
		float y = (i & 2) ? hi.y : lo.y;
		float wx = x * c - y * s;
		float wy = x * s + y * c;

		cornerMin.x = Q_min(cornerMin.x, wx);
		cornerMin.y = Q_min(cornerMin.y, wy);
		cornerMax.x = Q_max(cornerMax.x, wx);
		cornerMax.y = Q_max(cornerMax.y, wy);
	}

	const Vector &origin = pEdict->v.origin;
	*mins = Vector(origin.x + cornerMin.x, origin.y + cornerMin.y, origin.z + lo.z);
	*maxs = Vector(origin.x + cornerMax.x, origin.y + cornerMax.y, origin.z + hi.z);
}

Vector MonsterCenterOfMass(const edict_t *pEdict)
{
	Vector mins, maxs;
	MonsterBodyBounds(pEdict, &mins, &maxs);
	return (mins + maxs) * 0.5f;
}

Vector CombatantCenter(const edict_t *pEdict)
{
	if (IsMonsterEdict(pEdict))
		return MonsterCenterOfMass(pEdict);

	return pEdict->v.origin;
}

Vector CombatantFacingAngles(const edict_t *pEdict)
{
	if (IsMonsterEdict(pEdict))
		return pEdict->v.angles;

	return pEdict->v.v_angle + pEdict->v.punchangle;
}

// ---------------------------------------------------------------------------
// Friendly and ignored monsters (safe logic)
// ---------------------------------------------------------------------------
enum MonsterKind
{
	KIND_NORMAL,	// hostile once it sees the bot or hurts a player
	KIND_FRIENDLY,	// an ally of the players unless it hurts one
	KIND_IGNORED,	// ambient or scripted: ignored unless it hurts a player
};

struct MonsterClassEntry
{
	const char *classname;
	MonsterKind kind;
};

static const MonsterClassEntry s_monsterTable[] =
{
	// Half-Life
	{ "monster_scientist",				KIND_FRIENDLY },
	{ "monster_sitting_scientist",		KIND_FRIENDLY },
	{ "monster_barney",					KIND_FRIENDLY },
	// Opposing Force
	{ "monster_otis",					KIND_FRIENDLY },
	{ "monster_cleansuit_scientist",	KIND_FRIENDLY },
	{ "monster_sitting_cleansuit_scientist", KIND_FRIENDLY },
	{ "monster_rosenberg",				KIND_FRIENDLY },
	{ "monster_drillsergeant",			KIND_FRIENDLY },
	{ "monster_recruit",				KIND_FRIENDLY },
	{ "monster_human_grunt_ally",		KIND_FRIENDLY },
	{ "monster_human_medic_ally",		KIND_FRIENDLY },
	{ "monster_human_torch_ally",		KIND_FRIENDLY },
	// Blue Shift
	{ "monster_wheelchair",				KIND_FRIENDLY },

	// ambient critters, scripted props and things that can't be killed
	{ "monster_cockroach",				KIND_IGNORED },
	{ "monster_rat",					KIND_IGNORED },
	{ "monster_flyer",					KIND_IGNORED },
	{ "monster_flyer_flock",			KIND_IGNORED },
	{ "monster_gman",					KIND_IGNORED },
	{ "monster_generic",				KIND_IGNORED },
	{ "monster_furniture",				KIND_IGNORED },
	{ "monster_tentacle",				KIND_IGNORED },
};

static MonsterKind GetMonsterKind(const edict_t *pMonster)
{
	const char *classname = STRING(pMonster->v.classname);
	if (!classname)
		return KIND_NORMAL;

	for (const MonsterClassEntry &entry : s_monsterTable)
	{
		if (!Q_stricmp(classname, entry.classname))
			return entry.kind;
	}

	return KIND_NORMAL;
}

// ---------------------------------------------------------------------------
// Per-monster memory, indexed by entity index
// ---------------------------------------------------------------------------
struct MonsterRecord
{
	int serial;					// edict serial this record belongs to
	float lastHurtPlayer;		// when it last hurt a player, 0 = never
	uint32_t sawBots;			// bit (playerIndex - 1): it has seen this bot
	float relationTimestamp;	// when 'relation' was read from the game DLL
	int relation;				// cached IRelationship()/Classify() answer
};

static std::vector<MonsterRecord> s_records;
static std::vector<edict_t *> s_liveMonsters;
static float s_nextListUpdate = 0.0f;

static MonsterRecord *GetRecord(const edict_t *pMonster)
{
	int index = ENTINDEX(const_cast<edict_t *>(pMonster));
	if (index <= 0)
		return nullptr;

	if (index >= (int)s_records.size())
		s_records.resize(index + 64);

	MonsterRecord *rec = &s_records[index];
	if (rec->serial != pMonster->serialnumber)
	{
		memset(rec, 0, sizeof(*rec));
		rec->serial = pMonster->serialnumber;
	}

	return rec;
}

void Monsters_ServerActivate()
{
	s_records.clear();
	s_liveMonsters.clear();
	s_nextListUpdate = 0.0f;

	if (gpGlobals->maxEntities > 0)
		s_records.resize(gpGlobals->maxEntities + 1);
}

void Monsters_ServerDeactivate()
{
	s_records.clear();
	s_liveMonsters.clear();
	s_nextListUpdate = 0.0f;
}

void Monsters_Update()
{
	if (gpGlobals->time < s_nextListUpdate && gpGlobals->time + 1.0f > s_nextListUpdate)
		return;

	const float listInterval = 0.2f;
	s_nextListUpdate = gpGlobals->time + listInterval;

	s_liveMonsters.clear();

	for (int i = gpGlobals->maxClients + 1; i < gpGlobals->maxEntities; i++)
	{
		edict_t *pEdict = INDEXENT(i);
		if (!pEdict || pEdict->free)
			continue;

		if (IsMonsterAlive(pEdict) && !IsMonsterProjectile(pEdict))
			s_liveMonsters.push_back(pEdict);
	}
}

int Monsters_Count()
{
	return (int)s_liveMonsters.size();
}

edict_t *Monsters_Get(int i)
{
	if (i < 0 || i >= (int)s_liveMonsters.size())
		return nullptr;

	return s_liveMonsters[i];
}

void Monsters_OnPlayerHurt(edict_t *pMonster, edict_t *pVictim)
{
	if (!IsMonsterEdict(pMonster))
		return;

	MonsterRecord *rec = GetRecord(pMonster);
	if (rec)
		rec->lastHurtPlayer = gpGlobals->time;
}

// ---------------------------------------------------------------------------
// Safe logic: has the monster spotted the bot?
// ---------------------------------------------------------------------------
static bool MonsterCanSeeBot(edict_t *pMonster, edict_t *pBot)
{
	if (pBot->v.flags & FL_NOTARGET)
		return false;

	Vector eye = pMonster->v.origin + pMonster->v.view_ofs;
	if (pMonster->v.view_ofs.IsZero())
		eye = BodyCenter(pMonster);

	Vector target = EyePosition(pBot);
	Vector to = target - eye;

	// stock Half-Life monsters look this far
	const float sightRange = 2048.0f;
	if (to.IsLengthGreaterThan(sightRange))
		return false;

	// inside its view cone (stock monsters see 120 degrees: cos 60 = 0.5)
	const float viewCone = 0.5f;
	float yaw = Q_deg2rad(pMonster->v.angles.y);
	Vector2D facing(Q_cos(yaw), Q_sin(yaw));
	Vector2D to2D = to.Make2D();
	to2D.NormalizeInPlace();

	if (facing.x * to2D.x + facing.y * to2D.y < viewCone)
		return false;

	TraceResult result;
	UTIL_TraceLine(eye, target, ignore_monsters, ignore_glass, pMonster, &result);

	return result.flFraction == 1.0f || result.pHit == pBot;
}

// ---------------------------------------------------------------------------
// Game DLL relationship (AMXX module mode)
// ---------------------------------------------------------------------------

// Half-Life relationships (monsters.h)
#define R_AL	-2	// ally
#define R_FR	-1	// fear
#define R_NO	0	// no relationship
#define R_DL	1	// dislike: will attack
#define R_HT	2	// hate
#define R_NM	3	// nemesis

static bool s_gameRelationship = false;
static int s_vtableBase = 0;
static int s_irelationshipSlot = -1;
static int s_classifySlot = -1;

void Monsters_EnableGameRelationship(int vtableBase, int irelationshipSlot, int classifySlot)
{
	s_vtableBase = vtableBase;
	s_irelationshipSlot = irelationshipSlot;
	s_classifySlot = classifySlot;
	s_gameRelationship = (irelationshipSlot >= 0 || classifySlot >= 0);

	for (MonsterRecord &rec : s_records)
		rec.relationTimestamp = 0.0f;
}

void Monsters_DisableGameRelationship()
{
	s_gameRelationship = false;
	s_irelationshipSlot = -1;
	s_classifySlot = -1;
}

const char *Monsters_RelationshipSource()
{
	if (s_gameRelationship)
		return (s_irelationshipSlot >= 0) ? "IRelationship (AMX Mod X gamedata)" : "Classify (AMX Mod X gamedata)";

	return "safe logic";
}

static void *GetVirtualFunction(void *pThis, int slot)
{
	void **vtable = *reinterpret_cast<void ***>(reinterpret_cast<char *>(pThis) + s_vtableBase);
	return vtable ? vtable[slot] : nullptr;
}

// int CBaseMonster::IRelationship(CBaseEntity *pTarget)
static int CallIRelationship(void *pThis, void *pTarget)
{
	void *pfn = GetVirtualFunction(pThis, s_irelationshipSlot);
	if (!pfn)
		return R_NO;

#ifdef _WIN32
	// MSVC thiscall: 'this' in ecx, arguments on the stack, callee pops.
	// fastcall with a dummy edx argument matches it (as Ham Sandwich does).
	return reinterpret_cast<int (__fastcall *)(void *, int, void *)>(pfn)(pThis, 0, pTarget);
#else
	return reinterpret_cast<int (*)(void *, void *)>(pfn)(pThis, pTarget);
#endif
}

// int CBaseEntity::Classify()
static int CallClassify(void *pThis)
{
	void *pfn = GetVirtualFunction(pThis, s_classifySlot);
	if (!pfn)
		return 0;

#ifdef _WIN32
	return reinterpret_cast<int (__fastcall *)(void *, int)>(pfn)(pThis, 0);
#else
	return reinterpret_cast<int (*)(void *)>(pfn)(pThis);
#endif
}

// How a monster of a given class treats a player, from the stock Half-Life
// relationship table (CBaseMonster::IRelationship, the CLASS_PLAYER column)
static int RelationshipFromClass(int classify)
{
	static const int s_toPlayer[] =
	{
		R_NO,	// CLASS_NONE
		R_DL,	// CLASS_MACHINE
		R_NO,	// CLASS_PLAYER
		R_AL,	// CLASS_HUMAN_PASSIVE
		R_HT,	// CLASS_HUMAN_MILITARY
		R_HT,	// CLASS_ALIEN_MILITARY
		R_NO,	// CLASS_ALIEN_PASSIVE
		R_DL,	// CLASS_ALIEN_MONSTER
		R_DL,	// CLASS_ALIEN_PREY
		R_DL,	// CLASS_ALIEN_PREDATOR
		R_FR,	// CLASS_INSECT
		R_AL,	// CLASS_PLAYER_ALLY
		R_DL,	// CLASS_PLAYER_BIOWEAPON
		R_DL,	// CLASS_ALIEN_BIOWEAPON
		R_NO,	// CLASS_VEHICLE
	};

	const int CLASS_BARNACLE_ID = 99;
	if (classify == CLASS_BARNACLE_ID)
		return R_DL;

	if (classify < 0 || classify >= (int)ARRAYSIZE(s_toPlayer))
		return R_NO;

	return s_toPlayer[classify];
}

// Ask the game DLL. Returns false when it can't be asked.
static bool GetGameRelationship(edict_t *pMonster, edict_t *pBot, MonsterRecord *rec, int *relation)
{
	if (!s_gameRelationship || !pMonster->pvPrivateData || !pBot->pvPrivateData)
		return false;

	// the answer rarely changes: refresh it twice a second
	const float cacheTime = 0.5f;
	if (rec->relationTimestamp > 0.0f && gpGlobals->time - rec->relationTimestamp < cacheTime && gpGlobals->time >= rec->relationTimestamp)
	{
		*relation = rec->relation;
		return true;
	}

	int rel;
	if (s_irelationshipSlot >= 0)
		rel = CallIRelationship(pMonster->pvPrivateData, pBot->pvPrivateData);
	else
		rel = RelationshipFromClass(CallClassify(pMonster->pvPrivateData));

	// a mod with different vtables would answer garbage: don't trust it
	if (rel < R_AL || rel > R_NM)
		return false;

	rec->relation = rel;
	rec->relationTimestamp = gpGlobals->time;
	*relation = rel;
	return true;
}

// ---------------------------------------------------------------------------
// Disposition
// ---------------------------------------------------------------------------
MonsterDisposition Monster_GetDisposition(edict_t *pMonster, edict_t *pBot, bool canLook)
{
	if (!pBot || !IsMonsterAlive(pMonster) || IsMonsterProjectile(pMonster))
		return MONSTER_NEUTRAL;

	MonsterRecord *rec = GetRecord(pMonster);
	if (!rec)
		return MONSTER_NEUTRAL;

	// a friend that hurts a player stays an enemy for a while
	const float grudgeTime = 20.0f;
	bool everHurtPlayer = rec->lastHurtPlayer > 0.0f;
	bool recentlyHurtPlayer = everHurtPlayer && gpGlobals->time - rec->lastHurtPlayer < grudgeTime;

	int relation;
	if (GetGameRelationship(pMonster, pBot, rec, &relation))
	{
		if (relation == R_AL)
			return MONSTER_FRIENDLY;

		if (relation >= R_DL || everHurtPlayer)
			return MONSTER_HOSTILE;

		return MONSTER_NEUTRAL;
	}

	switch (GetMonsterKind(pMonster))
	{
	case KIND_FRIENDLY:
		return recentlyHurtPlayer ? MONSTER_HOSTILE : MONSTER_FRIENDLY;

	case KIND_IGNORED:
		return recentlyHurtPlayer ? MONSTER_HOSTILE : MONSTER_NEUTRAL;

	case KIND_NORMAL:
	default:
		break;
	}

	if (everHurtPlayer)
		return MONSTER_HOSTILE;

	int botIndex = ENTINDEX(pBot);
	uint32_t botBit = (botIndex >= 1 && botIndex <= 32) ? (1u << (botIndex - 1)) : 0;

	if (rec->sawBots & botBit)
		return MONSTER_HOSTILE;

	if (canLook && botBit && MonsterCanSeeBot(pMonster, pBot))
	{
		rec->sawBots |= botBit;
		return MONSTER_HOSTILE;
	}

	return MONSTER_NEUTRAL;
}
