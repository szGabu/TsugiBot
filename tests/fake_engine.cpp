// harness.cpp - a tiny fake Half-Life engine + game DLL + Metamod, used to
// smoke test the TsugiBot plugin without a real server.
//
// World: a 2048x2048 room with 256 unit walls, a pillar in the middle and two
// wall segments, all axis aligned boxes. Players are 32x32x72 boxes moved by
// RunPlayerMove with simple sliding collision. Every player carries an MP5
// style automatic weapon (id 4) and a crowbar (id 1); firing does hitscan
// damage. Deaths send DeathMsg; a dead player respawns when it presses a button.
//
// "monsters" and "amxx" modes add FL_MONSTER entities that stand still, see
// in a cone and claw players in reach. "amxx" loads the plugin the way AMX
// Mod X does (AMXX_Query, Metamod attach, AMXX_Attach) and hands it a fake
// gamedata, so the monsters' IRelationship() is called through their vtable.
// "dual" loads two copies at once and checks that only one runs.

#include <extdll.h>
#include <meta_api.h>
#include <usercmd.h>
#include <dlfcn.h>
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <sys/stat.h>
#include <stdarg.h>
#include "../src/amxx/amxx_api.h"
#include <studio.h>

// ---------------------------------------------------------------------------
// globals
// ---------------------------------------------------------------------------
static globalvars_t g_globals;
globalvars_t *gpGlobals = &g_globals;
static enginefuncs_t g_eng;
static const int MAX_EDICTS = 256;
static edict_t g_edicts[MAX_EDICTS];
static int g_numEdicts = 1;
static const int MAX_PLAYERS = 8;
static float g_time = 1.0f;
static bool g_verbose = false;

// plugin side
static meta_globals_t g_metaGlobals;
static mutil_funcs_t g_mutil;
static DLL_FUNCTIONS g_gameDll;
static gamedll_funcs_t g_gameDllFuncs = { &g_gameDll, nullptr };
static DLL_FUNCTIONS g_plugDll, g_plugDllPost;
static enginefuncs_t g_plugEng, g_plugEngPost;

// commands & cvars
static std::map<std::string, void (*)()> g_commands;
static std::map<std::string, cvar_t *> g_cvars;
static std::vector<std::string> g_cmdQueue;
static std::vector<std::string> g_argv;
static std::string g_args;

// per player game state
struct PlayerState
{
	bool inUse;
	char info[512];
	int userid;
	int activeWeapon;
	int clip;
	int ammo;
	float nextFire;
	float deathTime;
	bool attackHeld;
	int kills, deaths;
	float lastShotTime;
	float distanceMoved;
	Vector lastPos;
	int shotsFired, shotsHit;

	// gauss ("gauss" mode), after dlls/gauss.cpp
	int uranium;
	int grenades;		// AR grenades ("altfire" mode)
	int spawns;
	int gaussInAttack;		// 0 idle, 1 spinning up, 2 charging
	float gaussStartCharge, gaussIdle, gaussNextAmmoBurn, gaussAmmoStartCharge, nextAttack;

	// "longjump" mode
	unsigned short lastButtons;
	bool inLongJump;		// in the air from a long jump
	bool crashed;			// that long jump hit a wall
	int longJumps;
	int lastSide;
	float duckTime;		// pev->flDuckTime in seconds: 1 when duck goes down, counts to 0

	// "elevator" mode
	bool useHeld;
	bool rodeUp;		// rode the lift up and hasn't stepped off yet
};

// "longjump" mode: every player has the long jump module, players fall and
// jump (after pm_shared), and the floor has a deep pit in it
static bool g_longJumpMode = false;
static int g_longJumps = 0, g_ljCrashes = 0, g_ljPitFalls = 0, g_walkPitFalls = 0, g_ljNoLeap = 0;
static int g_ljCombat = 0, g_ljCombatLeft = 0, g_ljCombatRight = 0, g_ljCombatToward = 0, g_ljCombatAlternate = 0;
static const Vector g_pitMins(250, 250, -464), g_pitMaxs(700, 650, 0);
static cvar_t g_cvGravity = { "sv_gravity", "800", 0, 800.0f, nullptr };

// "elevator" mode: a mezzanine 160 units up that only a lift (a func_door
// named "lift1", with a negative lip like real maps use) reaches, and two
// func_buttons that fire it: one by the lift at the bottom, one on the
// mezzanine. Players fall and jump like in "longjump" mode.
static bool g_elevatorMode = false;
static edict_t *g_lift = nullptr;
enum { LIFT_BOTTOM, LIFT_UP, LIFT_TOP, LIFT_DOWN };
static int g_liftState = LIFT_BOTTOM;
static float g_liftReturnTime = 0.0f;
static const float g_liftTravel = 160.0f, g_liftSpeed = 100.0f, g_liftWait = 3.0f;
static int g_liftRidesUp = 0, g_liftRidesDown = 0, g_liftArrivals = 0, g_liftCalls = 0, g_liftPresses = 0, g_liftBlocked = 0;
static const Vector g_mezzMins(300, -1024, 144), g_mezzMaxs(1024, -300, 160);
static PlayerState g_player[MAX_PLAYERS + 1];

// "doors" mode: a room in the south wall whose only way in is a func_door
// nothing ever opens ("secret_door", like crossfire's unused room). The nav
// mesh goes through it, so bots must learn that it's shut. Halfway through
// the match the harness slides it open, and bots should then go in. Two
// more doors stand on the open floor: one a button opens, one a
// multi_manager fires; neither may be taken for sealed.
static bool g_doorsMode = false;
static edict_t *g_secretDoor = nullptr;
static float g_doorOpenTime = 0.0f;
static bool g_doorOpened = false;
static const Vector g_roomMins(-400, -1024, 0), g_roomMaxs(-100, -716, 256);
static const Vector g_doorMins(-290, -714, 0), g_doorMaxs(-210, -702, 128);
static float g_doorStallTime = 0.0f;			// bot time spent against the shut door
static float g_roomTimeShut = 0.0f, g_roomTimeOpen = 0.0f;	// bot time spent in the room
static std::string g_serverLog;

// "usedoors" mode: three rooms, each behind a shut door bots must open.
// "use": a use-only door. "seen": its button is on the pillar, in sight of
// the door. "far": its button is across the map, out of sight, so bots must
// leave it alone. Doors slide open, wait and shut again like CBaseDoor.
static bool g_useDoorsMode = false;
struct OpenDoor
{
	const char *name;
	Vector roomMins, roomMaxs, mins, maxs;	// the room, and its door
	edict_t *e, *button;
	int state;					// 0 shut, 1 opening, 2 open, 3 closing
	float shutTime;
	int opened;
	float roomTime, stallTime;
};
static OpenDoor g_openDoors[3] = {
	{ "use", Vector(-400, -1024, 0), Vector(-100, -716, 256), Vector(-290, -714, 0), Vector(-210, -702, 128) },
	{ "seen", Vector(-400, 716, 0), Vector(-100, 1024, 256), Vector(-290, 702, 0), Vector(-210, 714, 128) },
	{ "far", Vector(100, -1024, 0), Vector(400, -716, 256), Vector(210, -714, 0), Vector(290, -702, 128) },
};
static int g_doorDenied = 0;	// +use on nothing usable

// Stand-in for CBaseEntity/CBaseMonster: the plugin finds Classify() and
// IRelationship() through the vtable slots the fake gamedata gives it
// (Itanium ABI, no virtual destructor: slot 0, 1, 2).
static int g_irelationshipCalls = 0, g_classifyCalls = 0;

class FakeEntity
{
public:
	virtual void Spawn() {}
	virtual int Classify() { g_classifyCalls++; return m_classify; }
	virtual int IRelationship(FakeEntity *pTarget) { g_irelationshipCalls++; return pTarget ? m_relation : 0; }

	int m_classify = 0;
	int m_relation = 0;
};

static FakeEntity g_fakePlayerEntity[MAX_PLAYERS + 1];
static int g_nextUserId = 1;
static bool g_teamplay = false;
static int g_teamHits = 0, g_enemyHits = 0;
static cvar_t g_cvTeamplay = { "mp_teamplay", "0", 0, 0.0f, nullptr };

static const int MSG_WEAPONLIST = 64, MSG_CURWEAPON = 65, MSG_AMMOX = 66, MSG_DEATHMSG = 67, MSG_SAYTEXT = 68, MSG_TEXTMSG = 69;

// ---------------------------------------------------------------------------
// world geometry
// ---------------------------------------------------------------------------
struct Box { Vector mins, maxs; };
static std::vector<Box> g_world;

static void BuildWorld()
{
	// floor
	if (g_longJumpMode)
	{
		// around a pit that is deadly to fall in
		g_world.push_back({ Vector(-1100, -1100, -464), Vector(g_pitMins.x, 1100, 0) });
		g_world.push_back({ Vector(g_pitMaxs.x, -1100, -464), Vector(1100, 1100, 0) });
		g_world.push_back({ Vector(g_pitMins.x, -1100, -464), Vector(g_pitMaxs.x, g_pitMins.y, 0) });
		g_world.push_back({ Vector(g_pitMins.x, g_pitMaxs.y, -464), Vector(g_pitMaxs.x, 1100, 0) });
		g_world.push_back({ Vector(g_pitMins.x, g_pitMins.y, -528), Vector(g_pitMaxs.x, g_pitMaxs.y, -464) });
	}
	else
		g_world.push_back({ Vector(-1100, -1100, -64), Vector(1100, 1100, 0) });
	// ceiling
	g_world.push_back({ Vector(-1100, -1100, 256), Vector(1100, 1100, 320) });
	// outer walls
	g_world.push_back({ Vector(-1100, -1100, 0), Vector(-1024, 1100, 256) });
	g_world.push_back({ Vector(1024, -1100, 0), Vector(1100, 1100, 256) });
	g_world.push_back({ Vector(-1100, -1100, 0), Vector(1100, -1024, 256) });
	g_world.push_back({ Vector(-1100, 1024, 0), Vector(1100, 1100, 256) });
	// pillar
	g_world.push_back({ Vector(-128, -128, 0), Vector(128, 128, 256) });
	// mezzanine only the lift reaches
	if (g_elevatorMode)
		g_world.push_back({ g_mezzMins, g_mezzMaxs });
	// second floor with no way up: a mezzanine over open floor in one corner,
	// only reachable in the nav mesh through its own spawn seed
	if (getenv("HARNESS_UPPER"))
		g_world.push_back({ Vector(300, -1024, 120), Vector(1024, -300, 136) });
	// sealed room (only reachable in the nav mesh through its own spawn seed)
	if (getenv("HARNESS_ISLAND"))
	{
		g_world.push_back({ Vector(-400, -1000, 0), Vector(-100, -984, 256) });
		g_world.push_back({ Vector(-400, -716, 0), Vector(-100, -700, 256) });
		g_world.push_back({ Vector(-400, -1000, 0), Vector(-384, -700, 256) });
		g_world.push_back({ Vector(-116, -1000, 0), Vector(-100, -700, 256) });
	}
	// the room behind the secret door: side walls, and a front wall with a
	// doorway (and a lintel over the door)
	if (g_doorsMode)
	{
		g_world.push_back({ Vector(-416, -1024, 0), Vector(-400, -700, 256) });
		g_world.push_back({ Vector(-100, -1024, 0), Vector(-84, -700, 256) });
		g_world.push_back({ Vector(-416, -716, 0), Vector(g_doorMins.x, -700, 256) });
		g_world.push_back({ Vector(g_doorMaxs.x, -716, 0), Vector(-84, -700, 256) });
		g_world.push_back({ Vector(g_doorMins.x, -716, g_doorMaxs.z), Vector(g_doorMaxs.x, -700, 256) });
	}
	if (g_useDoorsMode)
	{
		for (const OpenDoor &d : g_openDoors)
		{
			float lo = d.mins.y - 2.0f, hi = d.maxs.y + 2.0f;		// the front wall
			float sideLo = fminf(d.roomMins.y, lo), sideHi = fmaxf(d.roomMaxs.y, hi);
			g_world.push_back({ Vector(d.roomMins.x - 16, sideLo, 0), Vector(d.roomMins.x, sideHi, 256) });
			g_world.push_back({ Vector(d.roomMaxs.x, sideLo, 0), Vector(d.roomMaxs.x + 16, sideHi, 256) });
			g_world.push_back({ Vector(d.roomMins.x - 16, lo, 0), Vector(d.mins.x, hi, 256) });
			g_world.push_back({ Vector(d.maxs.x, lo, 0), Vector(d.roomMaxs.x + 16, hi, 256) });
			g_world.push_back({ Vector(d.mins.x, lo, d.maxs.z), Vector(d.maxs.x, hi, 256) });
		}
	}
	// a thin wall the gauss can shoot through
	if (getenv("HARNESS_THINWALL"))
		g_world.push_back({ Vector(-500, -700, 0), Vector(-484, 0, 256) });
	// wall segments
	g_world.push_back({ Vector(-600, 300, 0), Vector(-560, 1024, 256) });
	if (!g_elevatorMode)	// it would cut the mezzanine in two
		g_world.push_back({ Vector(560, -1024, 0), Vector(600, -300, 256) });
}

// segment vs expanded box (slab method). returns fraction of hit and normal
static bool SegmentBox(const Vector &a, const Vector &b, const Vector &mins, const Vector &maxs, float &tHit, Vector &normal, bool &startSolid)
{
	float tmin = 0.0f, tmax = 1.0f;
	Vector d = b - a;
	int axisHit = -1;
	float sign = 0;

	startSolid = (a.x > mins.x && a.x < maxs.x && a.y > mins.y && a.y < maxs.y && a.z > mins.z && a.z < maxs.z);

	for (int i = 0; i < 3; i++)
	{
		if (fabs(d[i]) < 1e-6f)
		{
			if (a[i] <= mins[i] || a[i] >= maxs[i])
				return false;
		}
		else
		{
			float t1 = (mins[i] - a[i]) / d[i];
			float t2 = (maxs[i] - a[i]) / d[i];
			float s = -1;
			if (t1 > t2) { float tmp = t1; t1 = t2; t2 = tmp; s = 1; }
			if (t1 > tmin) { tmin = t1; axisHit = i; sign = s; }
			if (t2 < tmax) tmax = t2;
			if (tmin > tmax) return false;
		}
	}

	if (startSolid)
	{
		tHit = 0;
		normal = Vector(0, 0, 1);
		return true;
	}

	if (axisHit < 0)
		return false;

	tHit = tmin;
	normal = Vector(0, 0, 0);
	normal[axisHit] = sign;
	return true;
}

static void PlayerBox(edict_t *p, Vector &mins, Vector &maxs)
{
	mins = p->v.origin + p->v.mins;
	maxs = p->v.origin + p->v.maxs;
}

static void DoTrace(const Vector &start, const Vector &end, const Vector &hmins, const Vector &hmaxs, bool monsters, edict_t *skip, TraceResult *tr)
{
	memset(tr, 0, sizeof(*tr));
	tr->flFraction = 1.0f;
	tr->fInOpen = 1;

	float best = 1.0f;
	Vector bestNormal;
	edict_t *hit = nullptr;
	bool anyStartSolid = false;

	auto test = [&](const Vector &mins, const Vector &maxs, edict_t *ent)
	{
		float t; Vector n; bool ss;
		// minkowski sum with the hull
		Vector emins = mins - hmaxs;
		Vector emaxs = maxs - hmins;
		if (SegmentBox(start, end, emins, emaxs, t, n, ss))
		{
			if (ss)
				anyStartSolid = true;

			if (t < best || (ss && best > 0))
			{
				best = t;
				bestNormal = n;
				hit = ent;
			}
		}
	};

	for (const Box &b : g_world)
		test(b.mins, b.maxs, &g_edicts[0]);

	// brush entities (the lift, buttons) are solid to every trace
	for (int i = MAX_PLAYERS + 1; i < g_numEdicts; i++)
	{
		edict_t *b = &g_edicts[i];
		if (b == skip || b->free || b->v.solid != SOLID_BSP)
			continue;

		test(b->v.origin + b->v.mins, b->v.origin + b->v.maxs, b);
	}

	if (monsters)
	{
		for (int i = 1; i <= MAX_PLAYERS; i++)
		{
			edict_t *p = &g_edicts[i];
			if (p == skip || !g_player[i].inUse || p->v.deadflag != DEAD_NO || p->v.solid == SOLID_NOT)
				continue;

			Vector mins, maxs;
			PlayerBox(p, mins, maxs);
			test(mins, maxs, p);
		}

		for (int i = MAX_PLAYERS + 1; i < g_numEdicts; i++)
		{
			edict_t *m = &g_edicts[i];
			if (m == skip || m->free || !(m->v.flags & FL_MONSTER) || m->v.solid == SOLID_NOT)
				continue;

			test(m->v.absmin, m->v.absmax, m);
		}
	}

	if (best < 1.0f || anyStartSolid)
	{
		// back off a little like the engine does
		float dist = (end - start).Length();
		float frac = best;
		if (dist > 0.0f && frac > 0.0f)
			frac = fmax(0.0f, frac - 0.03125f / dist);

		tr->flFraction = frac;
		tr->vecPlaneNormal = bestNormal;
		tr->pHit = hit;
		tr->fStartSolid = anyStartSolid;
		tr->fAllSolid = anyStartSolid && best == 0.0f;
		tr->fInOpen = 0;
	}

	tr->vecEndPos = start + (end - start) * tr->flFraction;
	if (tr->vecPlaneNormal.Length() > 0)
		tr->flPlaneDist = DotProduct(tr->vecPlaneNormal, tr->vecEndPos);
}

// ---------------------------------------------------------------------------
// metamod-style routing of engine calls through the plugin hooks
// ---------------------------------------------------------------------------
#define ROUTE_VOID(fn, ...) \
	do { if (g_plugEng.fn) { g_metaGlobals.mres = MRES_IGNORED; g_plugEng.fn(__VA_ARGS__); if (g_metaGlobals.mres == MRES_SUPERCEDE) return; } } while (0)

#define ROUTE_RET(type, fn, ...) \
	do { if (g_plugEng.fn) { g_metaGlobals.mres = MRES_IGNORED; type r = g_plugEng.fn(__VA_ARGS__); if (g_metaGlobals.mres == MRES_SUPERCEDE) return r; } } while (0)

// ---------------------------------------------------------------------------
// engine functions
// ---------------------------------------------------------------------------
static int E_PrecacheModel(const char *s) { static int n = 1; return n++; }
static int E_PrecacheSound(const char *s) { return 1; }
static void E_SetModel(edict_t *e, const char *m) {}
static int E_ModelIndex(const char *m) { return 1; }
static void E_SetSize(edict_t *e, const float *mins, const float *maxs) { e->v.mins = mins; e->v.maxs = maxs; }
static void E_SetOrigin(edict_t *e, const float *org)
{
	e->v.origin = org;
	e->v.absmin = e->v.origin + e->v.mins;
	e->v.absmax = e->v.origin + e->v.maxs;
}
static void E_ChangeLevel(const char *, const char *) {}
static float E_VecToYaw(const float *rgflVector)
{
	if (rgflVector[1] == 0 && rgflVector[0] == 0)
		return 0;
	float yaw = (int)(atan2(rgflVector[1], rgflVector[0]) * 180 / M_PI);
	if (yaw < 0) yaw += 360;
	return yaw;
}
static void E_VecToAngles(const float *fwd, float *angles)
{
	float yaw, pitch;
	if (fwd[1] == 0 && fwd[0] == 0)
	{
		yaw = 0;
		pitch = (fwd[2] > 0) ? 90 : 270;
	}
	else
	{
		yaw = atan2(fwd[1], fwd[0]) * 180 / M_PI;
		if (yaw < 0) yaw += 360;
		float tmp = sqrt(fwd[0] * fwd[0] + fwd[1] * fwd[1]);
		pitch = atan2(fwd[2], tmp) * 180 / M_PI;
		if (pitch < 0) pitch += 360;
	}
	angles[0] = pitch; angles[1] = yaw; angles[2] = 0;
}
static void E_MoveToOrigin(edict_t *, const float *, float, int) {}
static void E_ChangeYaw(edict_t *) {}
static void E_ChangePitch(edict_t *) {}

static edict_t *E_FindEntityByString(edict_t *start, const char *field, const char *value)
{
	int i = start ? (int)(start - g_edicts) + 1 : 1;
	for (; i < g_numEdicts; i++)
	{
		edict_t *e = &g_edicts[i];
		if (e->free)
			continue;

		const char *s = nullptr;
		if (!strcmp(field, "classname")) s = STRING(e->v.classname);
		else if (!strcmp(field, "targetname")) s = STRING(e->v.targetname);
		else if (!strcmp(field, "netname")) s = STRING(e->v.netname);
		if (s && !strcmp(s, value))
			return e;
	}
	return &g_edicts[0];	// engine returns world when not found (FNullEnt)
}
static int E_GetEntityIllum(edict_t *) { return 128; }
static edict_t *E_FindEntityInSphere(edict_t *start, const float *org, float rad)
{
	int i = start ? (int)(start - g_edicts) + 1 : 1;
	Vector o(org);
	for (; i < g_numEdicts; i++)
	{
		edict_t *e = &g_edicts[i];
		if (e->free || !e->v.classname)
			continue;
		if ((e->v.origin - o).Length() <= rad)
			return e;
	}
	return &g_edicts[0];
}
static edict_t *E_FindClientInPVS(edict_t *) { return &g_edicts[0]; }
static edict_t *E_EntitiesInPVS(edict_t *) { return &g_edicts[0]; }
static void E_MakeVectors(const float *rgflVector)
{
	Vector a(rgflVector);
	float sy = sin(a.y * M_PI / 180), cy = cos(a.y * M_PI / 180);
	float sp = sin(a.x * M_PI / 180), cp = cos(a.x * M_PI / 180);
	float sr = sin(a.z * M_PI / 180), cr = cos(a.z * M_PI / 180);
	g_globals.v_forward = Vector(cp * cy, cp * sy, -sp);
	g_globals.v_right = Vector(-1 * sr * sp * cy + -1 * cr * -sy, -1 * sr * sp * sy + -1 * cr * cy, -1 * sr * cp);
	g_globals.v_up = Vector(cr * sp * cy + -sr * -sy, cr * sp * sy + -sr * cy, cr * cp);
}
static void E_AngleVectors(const float *angles, float *f, float *r, float *u)
{
	E_MakeVectors(angles);
	if (f) memcpy(f, &g_globals.v_forward, 12);
	if (r) memcpy(r, &g_globals.v_right, 12);
	if (u) memcpy(u, &g_globals.v_up, 12);
}
static edict_t *E_CreateEntity()
{
	for (int i = MAX_PLAYERS + 1; i < MAX_EDICTS; i++)
	{
		if (i >= g_numEdicts || g_edicts[i].free)
		{
			memset(&g_edicts[i], 0, sizeof(edict_t));
			g_edicts[i].serialnumber++;
			g_edicts[i].pvPrivateData = nullptr;
			if (i >= g_numEdicts) g_numEdicts = i + 1;
			return &g_edicts[i];
		}
	}
	return nullptr;
}
static void E_RemoveEntity(edict_t *e) { e->free = 1; e->serialnumber++; }
static edict_t *E_CreateNamedEntity(int className) { edict_t *e = E_CreateEntity(); e->v.classname = className; return e; }
static void E_MakeStatic(edict_t *) {}
static int E_EntIsOnFloor(edict_t *e) { return 1; }
static int E_DropToFloor(edict_t *) { return 1; }
static int E_WalkMove(edict_t *, float, float, int) { return 1; }
static void E_EmitSound(edict_t *entity, int channel, const char *sample, float volume, float attenuation, int fFlags, int pitch)
{
	ROUTE_VOID(pfnEmitSound, entity, channel, sample, volume, attenuation, fFlags, pitch);
}
static void E_EmitAmbientSound(edict_t *, float *, const char *, float, float, int, int) {}
static void E_TraceLine(const float *v1, const float *v2, int fNoMonsters, edict_t *skip, TraceResult *ptr)
{
	DoTrace(Vector(v1), Vector(v2), Vector(0, 0, 0), Vector(0, 0, 0), (fNoMonsters & 1) == 0, skip, ptr);
}
static void E_TraceToss(edict_t *, edict_t *, TraceResult *ptr) { memset(ptr, 0, sizeof(*ptr)); ptr->flFraction = 1; }
static int E_TraceMonsterHull(edict_t *, const float *, const float *, int, edict_t *, TraceResult *ptr) { memset(ptr, 0, sizeof(*ptr)); ptr->flFraction = 1; return 0; }
static void E_TraceHull(const float *v1, const float *v2, int fNoMonsters, int hullNumber, edict_t *skip, TraceResult *ptr)
{
	Vector mins, maxs;
	switch (hullNumber)
	{
	case 1: mins = Vector(-16, -16, -36); maxs = Vector(16, 16, 36); break;
	case 2: mins = Vector(-32, -32, -32); maxs = Vector(32, 32, 32); break;
	case 3: mins = Vector(-16, -16, -18); maxs = Vector(16, 16, 18); break;
	default: mins = maxs = Vector(0, 0, 0); break;
	}
	DoTrace(Vector(v1), Vector(v2), mins, maxs, (fNoMonsters & 1) == 0, skip, ptr);
}
static void E_TraceModel(const float *v1, const float *v2, int, edict_t *, TraceResult *ptr) { E_TraceLine(v1, v2, 1, nullptr, ptr); }
static const char *E_TraceTexture(edict_t *, const float *, const float *) { return "concrete"; }
static void E_TraceSphere(const float *v1, const float *v2, int, float, edict_t *, TraceResult *ptr) { E_TraceLine(v1, v2, 1, nullptr, ptr); }
static void E_GetAimVector(edict_t *, float, float *rgflReturn) { memset(rgflReturn, 0, 12); }

static void ExecuteCommandString(const std::string &line);

static void E_ServerCommand(const char *str) { g_cmdQueue.push_back(str); }
static void E_ServerExecute()
{
	while (!g_cmdQueue.empty())
	{
		std::string s = g_cmdQueue.front();
		g_cmdQueue.erase(g_cmdQueue.begin());
		ExecuteCommandString(s);
	}
}
static void E_ClientCommand(edict_t *, const char *, ...) {}
static void E_ParticleEffect(const float *, const float *, float, float) {}
static void E_LightStyle(int, const char *) {}
static int E_DecalIndex(const char *) { return 0; }
static int E_PointContents(const float *rgflVector)
{
	Vector p(rgflVector);
	for (const Box &b : g_world)
		if (p.x > b.mins.x && p.x < b.maxs.x && p.y > b.mins.y && p.y < b.maxs.y && p.z > b.mins.z && p.z < b.maxs.z)
			return CONTENTS_SOLID;
	return CONTENTS_EMPTY;
}

// messages (routed so the plugin sees the game DLL's messages)
static void E_MessageBegin(int msg_dest, int msg_type, const float *pOrigin, edict_t *ed) { ROUTE_VOID(pfnMessageBegin, msg_dest, msg_type, pOrigin, ed); }
static void E_MessageEnd() { ROUTE_VOID(pfnMessageEnd); }
static void E_WriteByte(int v) { ROUTE_VOID(pfnWriteByte, v); }
static void E_WriteChar(int v) { ROUTE_VOID(pfnWriteChar, v); }
static void E_WriteShort(int v) { ROUTE_VOID(pfnWriteShort, v); }
static void E_WriteLong(int v) { ROUTE_VOID(pfnWriteLong, v); }
static void E_WriteAngle(float v) { ROUTE_VOID(pfnWriteAngle, v); }
static void E_WriteCoord(float v) { ROUTE_VOID(pfnWriteCoord, v); }
static void E_WriteString(const char *v) { ROUTE_VOID(pfnWriteString, v); }
static void E_WriteEntity(int v) { ROUTE_VOID(pfnWriteEntity, v); }

static void E_CVarRegister(cvar_t *pCvar)
{
	if (!pCvar->string) pCvar->string = (char *)"";
	pCvar->value = atof(pCvar->string);
	g_cvars[pCvar->name] = pCvar;
}
static float E_CVarGetFloat(const char *name) { auto it = g_cvars.find(name); return it == g_cvars.end() ? 0.0f : it->second->value; }
static const char *E_CVarGetString(const char *name) { auto it = g_cvars.find(name); return it == g_cvars.end() ? "" : it->second->string; }
static void E_CVarSetString(const char *name, const char *value)
{
	auto it = g_cvars.find(name);
	if (it == g_cvars.end()) return;
	it->second->string = strdup(value);
	it->second->value = atof(value);
}
static void E_CVarSetFloat(const char *name, float value)
{
	char buf[64];
	snprintf(buf, sizeof(buf), "%g", value);
	E_CVarSetString(name, buf);
}
static cvar_t *E_CVarGetPointer(const char *name) { auto it = g_cvars.find(name); return it == g_cvars.end() ? nullptr : it->second; }

static void E_AlertMessage(ALERT_TYPE, const char *fmt, ...)
{
	if (!g_verbose) return;
	va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
}
static void E_EngineFprintf(void *, const char *, ...) {}
static void *E_PvAllocEntPrivateData(edict_t *e, int32 cb) { e->pvPrivateData = calloc(1, cb); return e->pvPrivateData; }
static void *E_PvEntPrivateData(edict_t *e) { return e->pvPrivateData; }
static void E_FreeEntPrivateData(edict_t *e) { free(e->pvPrivateData); e->pvPrivateData = nullptr; }
static const char *E_SzFromIndex(int i) { return (const char *)(size_t)i; }
static int E_AllocString(const char *s) { return (int)(size_t)strdup(s); }
static entvars_t *E_GetVarsOfEnt(edict_t *e) { return &e->v; }
static edict_t *E_PEntityOfEntOffset(int off) { return (edict_t *)((char *)g_edicts + off); }
static int E_EntOffsetOfPEntity(const edict_t *e) { return (int)((const char *)e - (const char *)g_edicts); }
static int E_IndexOfEdict(const edict_t *e) { return e ? (int)(e - g_edicts) : 0; }
static edict_t *E_PEntityOfEntIndex(int i) { return (i >= 0 && i < g_numEdicts) ? &g_edicts[i] : nullptr; }
static edict_t *E_FindEntityByVars(entvars_t *pev) { for (int i = 0; i < g_numEdicts; i++) if (&g_edicts[i].v == pev) return &g_edicts[i]; return nullptr; }
// One studio model with one sequence, for the monsters that use
// "models/fake_tall.mdl": its animation box is taller than its hull
static struct { studiohdr_t hdr; mstudioseqdesc_t seq; } g_fakeStudio;
static int g_modelPtrCalls = 0;
static void *E_GetModelPtr(edict_t *e)
{
	if (!e || !e->v.model || strcmp((const char *)(size_t)e->v.model, "models/fake_tall.mdl"))
		return nullptr;
	g_modelPtrCalls++;
	if (!g_fakeStudio.hdr.id)
	{
		g_fakeStudio.hdr.id = (('T' << 24) + ('S' << 16) + ('D' << 8) + 'I');
		g_fakeStudio.hdr.version = 10;
		g_fakeStudio.hdr.numseq = 1;
		g_fakeStudio.hdr.seqindex = (int)offsetof(decltype(g_fakeStudio), seq);
		g_fakeStudio.seq.bbmin[0] = -20; g_fakeStudio.seq.bbmin[1] = -20; g_fakeStudio.seq.bbmin[2] = 0;
		g_fakeStudio.seq.bbmax[0] = 20; g_fakeStudio.seq.bbmax[1] = 20; g_fakeStudio.seq.bbmax[2] = 80;
	}
	return &g_fakeStudio;
}
static int E_RegUserMsg(const char *name, int size) { return 0; }
static void E_AnimationAutomove(const edict_t *, float) {}
static void E_GetBonePosition(const edict_t *, int, float *, float *) {}
static uint32 E_FunctionFromName(const char *) { return 0; }
static const char *E_NameForFunction(uint32) { return ""; }
static void E_ClientPrintf(edict_t *, PRINT_TYPE, const char *s) { if (g_verbose) printf("%s", s); }
static void E_ServerPrint(const char *s) { printf("%s", s); if (g_doorsMode || g_useDoorsMode) g_serverLog += s; }
static const char *E_Cmd_Args()
{
	ROUTE_RET(const char *, pfnCmd_Args);
	return g_args.c_str();
}
static const char *E_Cmd_Argv(int argc)
{
	ROUTE_RET(const char *, pfnCmd_Argv, argc);
	return (argc >= 0 && argc < (int)g_argv.size()) ? g_argv[argc].c_str() : "";
}
static int E_Cmd_Argc()
{
	ROUTE_RET(int, pfnCmd_Argc);
	return (int)g_argv.size();
}
static void E_GetAttachment(const edict_t *, int, float *, float *) {}
static void E_CRC32_Init(CRC32_t *) {}
static void E_CRC32_ProcessBuffer(CRC32_t *, const void *, int) {}
static void E_CRC32_ProcessByte(CRC32_t *, unsigned char) {}
static CRC32_t E_CRC32_Final(CRC32_t c) { return c; }
static int32 E_RandomLong(int32 lo, int32 hi) { if (hi <= lo) return lo; return lo + rand() % (hi - lo + 1); }
static float E_RandomFloat(float lo, float hi) { return lo + (hi - lo) * (rand() / (float)RAND_MAX); }
static void E_SetView(const edict_t *, const edict_t *) {}
static float E_Time() { return g_time; }
static void E_CrosshairAngle(const edict_t *, float, float) {}

static std::string g_gameDir = "harnessgame";
static byte *E_LoadFileForMe(const char *filename, int *pLength)
{
	std::string path = g_gameDir + "/" + filename;
	FILE *f = fopen(path.c_str(), "rb");
	if (!f) { if (pLength) *pLength = 0; return nullptr; }
	fseek(f, 0, SEEK_END); long n = ftell(f); fseek(f, 0, SEEK_SET);
	byte *buf = (byte *)malloc(n + 1);
	fread(buf, 1, n, f); buf[n] = 0; fclose(f);
	if (pLength) *pLength = (int)n;
	return buf;
}
static void E_FreeFile(void *buffer) { free(buffer); }
static void E_EndSection(const char *) {}
static int E_CompareFileTime(const char *, const char *, int *r) { *r = 0; return 0; }
static void E_GetGameDir(char *szGetGameDir) { strcpy(szGetGameDir, g_gameDir.c_str()); }
static void E_Cvar_RegisterVariable(cvar_t *v) { E_CVarRegister(v); }
static void E_FadeClientVolume(const edict_t *, int, int, int, int) {}
static void E_SetClientMaxspeed(const edict_t *e, float s) { ((edict_t *)e)->v.maxspeed = s; }

static void Game_ClientPutInServer(edict_t *pEntity);

static edict_t *E_CreateFakeClient(const char *netname)
{
	for (int i = 1; i <= MAX_PLAYERS; i++)
	{
		if (g_player[i].inUse)
			continue;

		edict_t *e = &g_edicts[i];
		int serial = e->serialnumber;
		memset(e, 0, sizeof(*e));
		e->serialnumber = serial + 1;
		e->v.netname = E_AllocString(netname);
		e->v.flags = FL_CLIENT | FL_FAKECLIENT;
		e->v.pContainingEntity = e;

		memset(&g_player[i], 0, sizeof(g_player[i]));
		g_player[i].inUse = true;
		g_player[i].userid = g_nextUserId++;
		snprintf(g_player[i].info, sizeof(g_player[i].info), "\\name\\%s\\model\\gordon", netname);
		return e;
	}
	return nullptr;
}

static void E_RunPlayerMove(edict_t *fakeclient, const float *viewangles, float forwardmove, float sidemove, float upmove, unsigned short buttons, byte impulse, byte msec);

static int E_NumberOfEntities() { return g_numEdicts; }
static char *E_GetInfoKeyBuffer(edict_t *e)
{
	int i = E_IndexOfEdict(e);
	if (i >= 1 && i <= MAX_PLAYERS) return g_player[i].info;
	static char empty[1] = "";
	return empty;
}
static std::string InfoGet(const char *info, const char *key)
{
	std::string s(info);
	size_t pos = 0;
	while (pos < s.size() && s[pos] == '\\')
	{
		size_t k1 = pos + 1, k2 = s.find('\\', k1);
		if (k2 == std::string::npos) break;
		size_t v1 = k2 + 1, v2 = s.find('\\', v1);
		std::string k = s.substr(k1, k2 - k1), v = s.substr(v1, v2 == std::string::npos ? std::string::npos : v2 - v1);
		if (k == key) return v;
		if (v2 == std::string::npos) break;
		pos = v2;
	}
	return "";
}
static void InfoSet(char *info, size_t size, const char *key, const char *value)
{
	// rebuild without the key
	std::string s(info), out;
	size_t pos = 0;
	while (pos < s.size() && s[pos] == '\\')
	{
		size_t k1 = pos + 1, k2 = s.find('\\', k1);
		if (k2 == std::string::npos) break;
		size_t v1 = k2 + 1, v2 = s.find('\\', v1);
		std::string k = s.substr(k1, k2 - k1), v = s.substr(v1, v2 == std::string::npos ? std::string::npos : v2 - v1);
		if (k != key) out += "\\" + k + "\\" + v;
		if (v2 == std::string::npos) break;
		pos = v2;
	}
	out += std::string("\\") + key + "\\" + value;
	snprintf(info, size, "%s", out.c_str());
}
static char *E_InfoKeyValue(char *infobuffer, const char *key)
{
	static char buf[8][256]; static int n = 0;
	n = (n + 1) & 7;
	snprintf(buf[n], 256, "%s", InfoGet(infobuffer, key).c_str());
	return buf[n];
}
static void E_SetKeyValue(char *infobuffer, const char *key, const char *value) { InfoSet(infobuffer, 512, key, value); }
static void E_SetClientKeyValue(int clientIndex, char *infobuffer, const char *key, const char *value) { InfoSet(infobuffer, 512, key, value); }
static int E_IsMapValid(const char *) { return 1; }
static void E_StaticDecal(const float *, int, int, int) {}
static int E_PrecacheGeneric(const char *) { return 0; }
static int E_GetPlayerUserId(edict_t *e) { int i = E_IndexOfEdict(e); return (i >= 1 && i <= MAX_PLAYERS && g_player[i].inUse) ? g_player[i].userid : -1; }
static void E_BuildSoundMsg(edict_t *, int, const char *, float, float, int, int, int, int, const float *, edict_t *) {}
static int E_IsDedicatedServer() { return 1; }
static cvar_t *E_CVarGetPointer2(const char *n) { return E_CVarGetPointer(n); }
static unsigned int E_GetPlayerWONId(edict_t *) { return 0; }
static void E_Info_RemoveKey(char *, const char *) {}
static const char *E_GetPhysicsKeyValue(const edict_t *, const char *key) { return (g_longJumpMode && !strcmp(key, "slj")) ? "1" : ""; }
static void E_SetPhysicsKeyValue(const edict_t *, const char *, const char *) {}
static const char *E_GetPhysicsInfoString(const edict_t *) { return ""; }
static unsigned short E_PrecacheEvent(int, const char *) { return 1; }
static void E_PlaybackEvent(int flags, const edict_t *pInvoker, unsigned short eventindex, float delay, float *origin, float *angles, float fparam1, float fparam2, int iparam1, int iparam2, int bparam1, int bparam2)
{
	ROUTE_VOID(pfnPlaybackEvent, flags, pInvoker, eventindex, delay, origin, angles, fparam1, fparam2, iparam1, iparam2, bparam1, bparam2);
}
static unsigned char *E_SetFatPVS(float *) { return nullptr; }
static unsigned char *E_SetFatPAS(float *) { return nullptr; }
static int E_CheckVisibility(const edict_t *, unsigned char *) { return 1; }
static void E_DeltaSetField(struct delta_s *, const char *) {}
static void E_DeltaUnsetField(struct delta_s *, const char *) {}
static void E_DeltaAddEncoder(const char *, void (*)(struct delta_s *, const unsigned char *, const unsigned char *)) {}
static int E_GetCurrentPlayer() { return -1; }
static int E_CanSkipPlayer(const edict_t *) { return 0; }
static int E_DeltaFindField(struct delta_s *, const char *) { return -1; }
static void E_DeltaSetFieldByIndex(struct delta_s *, int) {}
static void E_DeltaUnsetFieldByIndex(struct delta_s *, int) {}
static void E_SetGroupMask(int, int) {}
static int E_CreateInstancedBaseline(int, struct entity_state_s *) { return 0; }
static void E_Cvar_DirectSet(struct cvar_s *var, const char *value) { var->string = strdup(value); var->value = atof(value); }
static void E_ForceUnmodified(FORCE_TYPE, float *, float *, const char *) {}
static void E_GetPlayerStats(const edict_t *, int *ping, int *loss) { *ping = 0; *loss = 0; }
static void E_AddServerCommand(const char *cmd_name, void (*function)(void)) { g_commands[cmd_name] = function; }
static qboolean E_Voice_GetClientListening(int, int) { return 1; }
static qboolean E_Voice_SetClientListening(int, int, qboolean) { return 1; }
static const char *E_GetPlayerAuthId(edict_t *e) { return "BOT"; }
static void *E_SequenceGet(const char *, const char *) { return nullptr; }
static void *E_SequencePickSentence(const char *, int, int *) { return nullptr; }
static int E_GetFileSize(const char *filename)
{
	struct stat st;
	std::string path = g_gameDir + "/" + filename;
	if (stat(path.c_str(), &st) != 0) return -1;
	return (int)st.st_size;
}
static unsigned int E_GetApproxWavePlayLen(const char *) { return 0; }
static int E_IsCareerMatch() { return 0; }
static int E_GetLocalizedStringLength(const char *) { return 0; }
static void E_RegisterTutorMessageShown(int) {}
static int E_GetTimesTutorMessageShown(int) { return 0; }
static void E_ProcessTutorMessageDecayBuffer(int *, int) {}
static void E_ConstructTutorMessageDecayBuffer(int *, int) {}
static void E_ResetTutorMessageDecayData() {}
static void E_QueryClientCvarValue(const edict_t *, const char *) {}
static void E_QueryClientCvarValue2(const edict_t *, const char *, int) {}
static int E_CheckParm(char *, char **) { return 0; }

// generic stubs for anything not implemented: report once
template <int N>
static int E_Unimplemented()
{
	static bool warned = false;
	if (!warned) { warned = true; printf("[harness] unimplemented engine function #%d called\n", N); }
	return 0;
}
template <int... I> struct Seq {};
template <int N, int... I> struct MakeSeq : MakeSeq<N - 1, N - 1, I...> {};
template <int... I> struct MakeSeq<0, I...> { typedef Seq<I...> type; };
template <int... I> static void FillStubs(void **table, Seq<I...>) { void *stubs[] = { (void *)&E_Unimplemented<I>... }; for (size_t i = 0; i < sizeof(stubs) / sizeof(stubs[0]); i++) table[i] = stubs[i]; }

static void BuildEngineTable()
{
	const int count = sizeof(enginefuncs_t) / sizeof(void *);
	FillStubs((void **)&g_eng, MakeSeq<count>::type());

	enginefuncs_t &e = g_eng;
	e.pfnPrecacheModel = (int (*)(char *))E_PrecacheModel;
	e.pfnPrecacheSound = (int (*)(char *))E_PrecacheSound;
	e.pfnSetModel = E_SetModel;
	e.pfnModelIndex = E_ModelIndex;
	e.pfnSetSize = E_SetSize;
	e.pfnChangeLevel = (void (*)(char *, char *))E_ChangeLevel;
	e.pfnVecToYaw = E_VecToYaw;
	e.pfnVecToAngles = E_VecToAngles;
	e.pfnMoveToOrigin = E_MoveToOrigin;
	e.pfnChangeYaw = E_ChangeYaw;
	e.pfnChangePitch = E_ChangePitch;
	e.pfnFindEntityByString = E_FindEntityByString;
	e.pfnGetEntityIllum = E_GetEntityIllum;
	e.pfnFindEntityInSphere = E_FindEntityInSphere;
	e.pfnFindClientInPVS = E_FindClientInPVS;
	e.pfnEntitiesInPVS = E_EntitiesInPVS;
	e.pfnMakeVectors = E_MakeVectors;
	e.pfnAngleVectors = E_AngleVectors;
	e.pfnCreateEntity = E_CreateEntity;
	e.pfnRemoveEntity = E_RemoveEntity;
	e.pfnCreateNamedEntity = E_CreateNamedEntity;
	e.pfnMakeStatic = E_MakeStatic;
	e.pfnEntIsOnFloor = E_EntIsOnFloor;
	e.pfnDropToFloor = E_DropToFloor;
	e.pfnWalkMove = E_WalkMove;
	e.pfnSetOrigin = E_SetOrigin;
	e.pfnEmitSound = E_EmitSound;
	e.pfnEmitAmbientSound = E_EmitAmbientSound;
	e.pfnTraceLine = E_TraceLine;
	e.pfnTraceToss = E_TraceToss;
	e.pfnTraceMonsterHull = E_TraceMonsterHull;
	e.pfnTraceHull = E_TraceHull;
	e.pfnTraceModel = E_TraceModel;
	e.pfnTraceTexture = E_TraceTexture;
	e.pfnTraceSphere = E_TraceSphere;
	e.pfnGetAimVector = E_GetAimVector;
	e.pfnServerCommand = (void (*)(char *))E_ServerCommand;
	e.pfnServerExecute = E_ServerExecute;
	e.pfnClientCommand = (void (*)(edict_t *, char *, ...))E_ClientCommand;
	e.pfnParticleEffect = E_ParticleEffect;
	e.pfnLightStyle = (void (*)(int, char *))E_LightStyle;
	e.pfnDecalIndex = E_DecalIndex;
	e.pfnPointContents = E_PointContents;
	e.pfnMessageBegin = E_MessageBegin;
	e.pfnMessageEnd = E_MessageEnd;
	e.pfnWriteByte = E_WriteByte;
	e.pfnWriteChar = E_WriteChar;
	e.pfnWriteShort = E_WriteShort;
	e.pfnWriteLong = E_WriteLong;
	e.pfnWriteAngle = E_WriteAngle;
	e.pfnWriteCoord = E_WriteCoord;
	e.pfnWriteString = E_WriteString;
	e.pfnWriteEntity = E_WriteEntity;
	e.pfnCVarRegister = E_CVarRegister;
	e.pfnCVarGetFloat = E_CVarGetFloat;
	e.pfnCVarGetString = E_CVarGetString;
	e.pfnCVarSetFloat = E_CVarSetFloat;
	e.pfnCVarSetString = E_CVarSetString;
	e.pfnAlertMessage = E_AlertMessage;
	e.pfnEngineFprintf = E_EngineFprintf;
	e.pfnPvAllocEntPrivateData = E_PvAllocEntPrivateData;
	e.pfnPvEntPrivateData = E_PvEntPrivateData;
	e.pfnFreeEntPrivateData = E_FreeEntPrivateData;
	e.pfnSzFromIndex = E_SzFromIndex;
	e.pfnAllocString = E_AllocString;
	e.pfnGetVarsOfEnt = E_GetVarsOfEnt;
	e.pfnPEntityOfEntOffset = E_PEntityOfEntOffset;
	e.pfnEntOffsetOfPEntity = E_EntOffsetOfPEntity;
	e.pfnIndexOfEdict = E_IndexOfEdict;
	e.pfnPEntityOfEntIndex = E_PEntityOfEntIndex;
	e.pfnFindEntityByVars = E_FindEntityByVars;
	e.pfnGetModelPtr = E_GetModelPtr;
	e.pfnRegUserMsg = E_RegUserMsg;
	e.pfnAnimationAutomove = E_AnimationAutomove;
	e.pfnGetBonePosition = E_GetBonePosition;
	e.pfnFunctionFromName = E_FunctionFromName;
	e.pfnNameForFunction = E_NameForFunction;
	e.pfnClientPrintf = E_ClientPrintf;
	e.pfnServerPrint = E_ServerPrint;
	e.pfnCmd_Args = E_Cmd_Args;
	e.pfnCmd_Argv = E_Cmd_Argv;
	e.pfnCmd_Argc = E_Cmd_Argc;
	e.pfnGetAttachment = E_GetAttachment;
	e.pfnCRC32_Init = E_CRC32_Init;
	e.pfnCRC32_ProcessBuffer = E_CRC32_ProcessBuffer;
	e.pfnCRC32_ProcessByte = E_CRC32_ProcessByte;
	e.pfnCRC32_Final = E_CRC32_Final;
	e.pfnRandomLong = E_RandomLong;
	e.pfnRandomFloat = E_RandomFloat;
	e.pfnSetView = E_SetView;
	e.pfnTime = E_Time;
	e.pfnCrosshairAngle = E_CrosshairAngle;
	e.pfnLoadFileForMe = (byte *(*)(char *, int *))E_LoadFileForMe;
	e.pfnFreeFile = E_FreeFile;
	e.pfnEndSection = E_EndSection;
	e.pfnCompareFileTime = (int (*)(char *, char *, int *))E_CompareFileTime;
	e.pfnGetGameDir = E_GetGameDir;
	e.pfnCvar_RegisterVariable = E_Cvar_RegisterVariable;
	e.pfnFadeClientVolume = E_FadeClientVolume;
	e.pfnSetClientMaxspeed = E_SetClientMaxspeed;
	e.pfnCreateFakeClient = E_CreateFakeClient;
	e.pfnRunPlayerMove = E_RunPlayerMove;
	e.pfnNumberOfEntities = E_NumberOfEntities;
	e.pfnGetInfoKeyBuffer = E_GetInfoKeyBuffer;
	e.pfnInfoKeyValue = (char *(*)(char *, char *))E_InfoKeyValue;
	e.pfnSetKeyValue = (void (*)(char *, char *, char *))E_SetKeyValue;
	e.pfnSetClientKeyValue = (void (*)(int, char *, char *, char *))E_SetClientKeyValue;
	e.pfnIsMapValid = (int (*)(char *))E_IsMapValid;
	e.pfnStaticDecal = E_StaticDecal;
	e.pfnPrecacheGeneric = (int (*)(char *))E_PrecacheGeneric;
	e.pfnGetPlayerUserId = E_GetPlayerUserId;
	e.pfnBuildSoundMsg = E_BuildSoundMsg;
	e.pfnIsDedicatedServer = E_IsDedicatedServer;
	e.pfnCVarGetPointer = E_CVarGetPointer2;
	e.pfnGetPlayerWONId = E_GetPlayerWONId;
	e.pfnInfo_RemoveKey = E_Info_RemoveKey;
	e.pfnGetPhysicsKeyValue = E_GetPhysicsKeyValue;
	e.pfnSetPhysicsKeyValue = E_SetPhysicsKeyValue;
	e.pfnGetPhysicsInfoString = E_GetPhysicsInfoString;
	e.pfnPrecacheEvent = E_PrecacheEvent;
	e.pfnPlaybackEvent = E_PlaybackEvent;
	e.pfnSetFatPVS = E_SetFatPVS;
	e.pfnSetFatPAS = E_SetFatPAS;
	e.pfnCheckVisibility = E_CheckVisibility;
	e.pfnDeltaSetField = E_DeltaSetField;
	e.pfnDeltaUnsetField = E_DeltaUnsetField;
	e.pfnDeltaAddEncoder = E_DeltaAddEncoder;
	e.pfnGetCurrentPlayer = E_GetCurrentPlayer;
	e.pfnCanSkipPlayer = E_CanSkipPlayer;
	e.pfnDeltaFindField = E_DeltaFindField;
	e.pfnDeltaSetFieldByIndex = E_DeltaSetFieldByIndex;
	e.pfnDeltaUnsetFieldByIndex = E_DeltaUnsetFieldByIndex;
	e.pfnSetGroupMask = E_SetGroupMask;
	e.pfnCreateInstancedBaseline = E_CreateInstancedBaseline;
	e.pfnCvar_DirectSet = E_Cvar_DirectSet;
	e.pfnForceUnmodified = E_ForceUnmodified;
	e.pfnGetPlayerStats = E_GetPlayerStats;
	e.pfnAddServerCommand = (void (*)(char *, void (*)(void)))E_AddServerCommand;
	e.pfnVoice_GetClientListening = E_Voice_GetClientListening;
	e.pfnVoice_SetClientListening = E_Voice_SetClientListening;
	e.pfnGetPlayerAuthId = E_GetPlayerAuthId;
	e.pfnSequenceGet = E_SequenceGet;
	e.pfnSequencePickSentence = E_SequencePickSentence;
	e.pfnGetFileSize = E_GetFileSize;
	e.pfnGetApproxWavePlayLen = E_GetApproxWavePlayLen;
	e.pfnIsCareerMatch = E_IsCareerMatch;
	e.pfnGetLocalizedStringLength = E_GetLocalizedStringLength;
	e.pfnRegisterTutorMessageShown = E_RegisterTutorMessageShown;
	e.pfnGetTimesTutorMessageShown = E_GetTimesTutorMessageShown;
	e.ProcessTutorMessageDecayBuffer = E_ProcessTutorMessageDecayBuffer;
	e.ConstructTutorMessageDecayBuffer = E_ConstructTutorMessageDecayBuffer;
	e.ResetTutorMessageDecayData = E_ResetTutorMessageDecayData;
	e.pfnQueryClientCvarValue = E_QueryClientCvarValue;
	e.pfnQueryClientCvarValue2 = E_QueryClientCvarValue2;
	e.pfnCheckParm = E_CheckParm;
}

// ---------------------------------------------------------------------------
// console
// ---------------------------------------------------------------------------
static void Tokenize(const std::string &line)
{
	g_argv.clear();
	g_args.clear();
	size_t i = 0;
	while (i < line.size())
	{
		while (i < line.size() && isspace((unsigned char)line[i])) i++;
		if (i >= line.size()) break;
		std::string tok;
		if (line[i] == '"')
		{
			i++;
			while (i < line.size() && line[i] != '"') tok += line[i++];
			i++;
		}
		else
		{
			while (i < line.size() && !isspace((unsigned char)line[i])) tok += line[i++];
		}
		if (g_argv.size() == 1) g_args = line.substr(line.find(g_argv[0]) + g_argv[0].size() + 1);
		g_argv.push_back(tok);
	}
}

static void Game_ClientDisconnect(edict_t *e);

static void ExecuteCommandString(const std::string &raw)
{
	std::string line = raw;
	while (!line.empty() && (line.back() == '\n' || line.back() == ';')) line.pop_back();
	Tokenize(line);
	if (g_argv.empty()) return;

	if (g_argv[0] == "kick" && g_argv.size() > 1 && g_argv[1][0] == '#')
	{
		int uid = atoi(g_argv[1].c_str() + 1);
		for (int i = 1; i <= MAX_PLAYERS; i++)
			if (g_player[i].inUse && g_player[i].userid == uid)
				Game_ClientDisconnect(&g_edicts[i]);
		return;
	}

	auto it = g_commands.find(g_argv[0]);
	if (it != g_commands.end()) { it->second(); return; }

	auto cv = g_cvars.find(g_argv[0]);
	if (cv != g_cvars.end())
	{
		if (g_argv.size() > 1) E_CVarSetString(g_argv[0].c_str(), g_argv[1].c_str());
		else printf("\"%s\" is \"%s\"\n", cv->second->name, cv->second->string);
		return;
	}

	printf("[harness] unknown command: %s\n", line.c_str());
}

static void Console(const char *cmd)
{
	printf("] %s\n", cmd);
	E_ServerCommand(cmd);
	E_ServerExecute();
}

// ---------------------------------------------------------------------------
// fake game DLL
// ---------------------------------------------------------------------------
static const int WEAPON_CROWBAR = 1, WEAPON_GLOCK = 2, WEAPON_MP5 = 4, WEAPON_SHOTGUN = 5, WEAPON_GAUSS = 7;
static const int AMMO_ARGRENADES = 4;
static bool IsGun(int w) { return w == WEAPON_MP5 || w == WEAPON_GLOCK || w == WEAPON_SHOTGUN; }

// "altfire" mode: each bot gets a glock, an MP5 with grenades or a shotgun
static bool g_altMode = false;
static int g_altUses[8], g_altEmpty = 0, g_altReloads = 0;
static float g_altMin[8] = { 1e9f, 1e9f, 1e9f, 1e9f, 1e9f, 1e9f, 1e9f, 1e9f }, g_altMax[8];
static const int AMMO_URANIUM = 3;
static bool g_gaussMode = false;

// gauss statistics
static int g_gaussClicks = 0;	// primary fire with 1 cell: only clicks
static int g_gaussCharged = 0, g_gaussPrimary = 0, g_gaussZaps = 0, g_gaussWasted = 0, g_gaussForced = 0;
static float g_gaussMinHeld = 1e9f, g_gaussMaxHeld = 0.0f, g_gaussHeldSum = 0.0f;

static void SendCurWeapon(int i)
{
	PlayerState &ps = g_player[i];
	E_MessageBegin(MSG_ONE, MSG_CURWEAPON, nullptr, &g_edicts[i]);
	E_WriteByte(1);
	E_WriteByte(ps.activeWeapon);
	E_WriteByte(IsGun(ps.activeWeapon) ? ps.clip : 255);
	E_MessageEnd();
}

static void SendUranium(int i)
{
	E_MessageBegin(MSG_ONE, MSG_AMMOX, nullptr, &g_edicts[i]);
	E_WriteByte(AMMO_URANIUM);
	E_WriteByte(g_player[i].uranium);
	E_MessageEnd();
}

static void SendAmmo(int i)
{
	E_MessageBegin(MSG_ONE, MSG_AMMOX, nullptr, &g_edicts[i]);
	E_WriteByte(2);
	E_WriteByte(g_player[i].ammo);
	E_MessageEnd();
}

static void SendWeaponList(int i)
{
	struct { const char *name; int ammo1, max1, slot, pos, id; } list[] = {
		{ "weapon_crowbar", -1, -1, 0, 0, WEAPON_CROWBAR },
		{ "weapon_9mmAR", 2, 250, 2, 0, WEAPON_MP5 },
		{ "weapon_9mmhandgun", 2, 250, 1, 0, WEAPON_GLOCK },
		{ "weapon_shotgun", 2, 250, 2, 1, WEAPON_SHOTGUN },
		{ "weapon_gauss", AMMO_URANIUM, 100, 3, 1, WEAPON_GAUSS },
	};
	for (auto &w : list)
	{
		E_MessageBegin(MSG_ONE, MSG_WEAPONLIST, nullptr, &g_edicts[i]);
		E_WriteString(w.name);
		E_WriteByte(w.ammo1); E_WriteByte(w.max1);
		bool grenades = g_altMode && w.id == WEAPON_MP5;
		E_WriteByte(grenades ? AMMO_ARGRENADES : -1); E_WriteByte(grenades ? 10 : -1);
		E_WriteByte(w.slot); E_WriteByte(w.pos); E_WriteByte(w.id); E_WriteByte(0);
		E_MessageEnd();
	}
}

static std::vector<Vector> g_spawns;

// ---------------------------------------------------------------------------
// items and wall chargers ("items" mode)
// ---------------------------------------------------------------------------
static bool g_itemsMode = false;

struct WorldItem
{
	edict_t *e;
	float respawnTime;
	int juice;				// chargers only
	float nextCharge;
	int picks;
};
static std::vector<WorldItem> g_items;
static std::vector<std::string> g_pickLog;

static edict_t *SpawnItem(const char *classname, const Vector &origin)
{
	edict_t *e = E_CreateEntity();
	e->v.classname = E_AllocString(classname);
	e->v.solid = SOLID_TRIGGER;
	e->v.movetype = MOVETYPE_TOSS;
	e->v.mins = Vector(-16, -16, 0);
	e->v.maxs = Vector(16, 16, 16);
	E_SetOrigin(e, origin);
	g_items.push_back({ e, 0.0f, 0, 0.0f, 0 });
	return e;
}

// a brush charger on a wall; the real engine has no origin for brushes, but the
// fake FindEntityInSphere measures from the origin, so keep it at the center
static edict_t *SpawnCharger(const char *classname, const Vector &mins, const Vector &maxs, int juice)
{
	edict_t *e = E_CreateEntity();
	e->v.classname = E_AllocString(classname);
	e->v.solid = SOLID_BSP;
	e->v.movetype = MOVETYPE_PUSH;
	e->v.origin = (mins + maxs) * 0.5f;
	e->v.absmin = mins;
	e->v.absmax = maxs;
	e->v.frame = 0;
	g_items.push_back({ e, 0.0f, juice, 0.0f, 0 });
	return e;
}

static void UpdateItems(int i, edict_t *player, unsigned short buttons)
{
	for (auto &it : g_items)
	{
		edict_t *e = it.e;
		const char *cls = STRING(e->v.classname);

		if (e->v.solid == SOLID_BSP)
		{
			if (!(buttons & IN_USE) || it.juice <= 0 || g_time < it.nextCharge)
				continue;

			// within use range of the bounds, and looking at it
			Vector closest;
			for (int k = 0; k < 3; k++) closest[k] = std::max(e->v.absmin[k], std::min(player->v.origin[k], e->v.absmax[k]));
			if ((closest - player->v.origin).Length() > 64.0f)
				continue;
			E_MakeVectors(player->v.v_angle);
			Vector los = e->v.origin - (player->v.origin + player->v.view_ofs);
			if (DotProduct(los.Normalize(), g_globals.v_forward) < 0.7f)
				continue;

			bool suit = !strcmp(cls, "func_recharge");
			float &stat = suit ? player->v.armorvalue : player->v.health;
			if (stat >= 100.0f)
				continue;

			stat += 1.0f;
			it.juice--;
			it.nextCharge = g_time + 0.1f;
			if (it.picks++ == 0) { printf("[harness] %s used %s\n", STRING(player->v.netname), cls); g_pickLog.push_back(cls); }
			if (it.juice <= 0) e->v.frame = 1;
			continue;
		}

		if (e->v.effects & EF_NODRAW)
		{
			if (g_time >= it.respawnTime) { e->v.effects &= ~EF_NODRAW; e->v.solid = SOLID_TRIGGER; }
			continue;
		}

		if (std::fabs(e->v.origin.x - player->v.origin.x) > 32.0f || std::fabs(e->v.origin.y - player->v.origin.y) > 32.0f)
			continue;

		bool taken = false;
		if (!strcmp(cls, "item_battery") && player->v.armorvalue < 100.0f) { player->v.armorvalue = std::min(100.0f, player->v.armorvalue + 15.0f); taken = true; }
		else if (!strcmp(cls, "item_healthkit") && player->v.health < 100.0f) { player->v.health = std::min(100.0f, player->v.health + 25.0f); taken = true; }
		else if (!strcmp(cls, "ammo_9mmclip") && g_player[i].ammo < 250) { g_player[i].ammo = std::min(250, g_player[i].ammo + 50); SendAmmo(i); taken = true; }
		else if (!strcmp(cls, "weapon_9mmAR") && !(player->v.weapons & (1 << WEAPON_MP5)))
		{
			player->v.weapons |= (1 << WEAPON_MP5);
			g_player[i].ammo = std::max(g_player[i].ammo, 150);
			g_player[i].clip = 50;
			SendAmmo(i);
			taken = true;
		}

		if (taken)
		{
			e->v.effects |= EF_NODRAW;
			e->v.solid = SOLID_NOT;
			it.respawnTime = g_time + 20.0f;
			it.picks++;
			printf("[harness] t=%.1f %s picked %s (hp=%.0f armor=%.0f)\n", g_time, STRING(player->v.netname), cls, player->v.health, player->v.armorvalue);
			g_pickLog.push_back(cls);
		}
	}
}

static void SpawnPlayer(int i)
{
	edict_t *e = &g_edicts[i];
	PlayerState &ps = g_player[i];

	Vector spot = g_spawns[rand() % g_spawns.size()];

	// "elevator": the first spawn is on the mezzanine, with the lift down
	// below, so the bot has to call it before it can ride down
	static bool firstSpawn = true;
	if (g_elevatorMode && firstSpawn)
		spot = g_spawns.back();
	firstSpawn = false;
	e->v.classname = E_AllocString("player");
	e->v.health = 100;
	e->v.max_health = 100;
	e->v.deadflag = DEAD_NO;
	e->v.solid = SOLID_SLIDEBOX;
	e->v.movetype = MOVETYPE_WALK;
	e->v.takedamage = DAMAGE_AIM;
	e->v.flags |= FL_ONGROUND;
	e->v.mins = Vector(-16, -16, -36);
	e->v.maxs = Vector(16, 16, 36);
	e->v.view_ofs = Vector(0, 0, 28);
	e->v.weapons = (1 << WEAPON_CROWBAR) | (1 << WEAPON_MP5);
	e->v.fov = 90;
	e->v.angles = e->v.v_angle = Vector(0, (float)(rand() % 360), 0);
	e->v.velocity = Vector(0, 0, 0);
	E_SetOrigin(e, spot);
	ps.inLongJump = false;

	if (g_teamplay)
		e->v.team = (i % 2) + 1;

	ps.activeWeapon = WEAPON_MP5;
	ps.clip = 50;
	ps.ammo = 150;

	if (g_itemsMode)
	{
		// hurt, no armor, only a crowbar, wearing the HEV suit (needed by chargers)
		e->v.health = 40;
		e->v.armorvalue = 0;
		e->v.weapons = (1 << WEAPON_CROWBAR) | (1u << 31);
		ps.activeWeapon = WEAPON_CROWBAR;
		ps.clip = 0;
		ps.ammo = 0;
		SendCurWeapon(i);
		SendAmmo(i);
	}
	ps.lastPos = spot;
	ps.gaussInAttack = 0;
	ps.nextAttack = 0.0f;

	if (g_altMode)
	{
		// one of the three alt fire weapons, by turns
		static const int guns[3] = { WEAPON_GLOCK, WEAPON_MP5, WEAPON_SHOTGUN };
		int gun = guns[(i + ps.spawns++) % 3];
		e->v.weapons = (1 << WEAPON_CROWBAR) | (1 << gun);
		ps.activeWeapon = gun;
		ps.grenades = gun == WEAPON_MP5 ? 10 : 0;
		E_MessageBegin(MSG_ONE, MSG_AMMOX, nullptr, e);
		E_WriteByte(AMMO_ARGRENADES); E_WriteByte(ps.grenades);
		E_MessageEnd();
	}

	if (g_gaussMode)
	{
		// a gauss and a crowbar
		e->v.weapons = (1 << WEAPON_CROWBAR) | (1 << WEAPON_GAUSS);
		ps.activeWeapon = WEAPON_GAUSS;
		ps.clip = 0;
		ps.ammo = 0;
		ps.uranium = 41;	// odd, so bots end up with a single cell
		SendUranium(i);
	}

	SendCurWeapon(i);
	SendAmmo(i);
}

static qboolean Game_ClientConnect(edict_t *, const char *, const char *, char[128]) { return TRUE; }

static void Game_ClientPutInServer(edict_t *e)
{
	int i = E_IndexOfEdict(e);
	e->pvPrivateData = &g_fakePlayerEntity[i];	// the game's CBasePlayer
	SendWeaponList(i);
	SpawnPlayer(i);

	if (g_plugDllPost.pfnClientPutInServer)
		g_plugDllPost.pfnClientPutInServer(e);
}

static void Game_ClientDisconnect(edict_t *e)
{
	if (g_plugDll.pfnClientDisconnect)
		g_plugDll.pfnClientDisconnect(e);

	int i = E_IndexOfEdict(e);
	g_player[i].inUse = false;
	e->pvPrivateData = nullptr;
	e->v.flags = 0;
	e->v.solid = SOLID_NOT;
	e->v.netname = 0;
	e->serialnumber++;
}

static void Game_ClientCommand(edict_t *e)
{
	int i = E_IndexOfEdict(e);
	const char *cmd = E_Cmd_Argv(0);
	if (!strcmp(cmd, "weapon_crowbar")) { g_player[i].activeWeapon = WEAPON_CROWBAR; SendCurWeapon(i); }
	else if (!strcmp(cmd, "weapon_9mmAR")) { g_player[i].activeWeapon = WEAPON_MP5; SendCurWeapon(i); }
	else if (!strcmp(cmd, "weapon_9mmhandgun") && (e->v.weapons & (1 << WEAPON_GLOCK))) { g_player[i].activeWeapon = WEAPON_GLOCK; SendCurWeapon(i); }
	else if (!strcmp(cmd, "weapon_shotgun") && (e->v.weapons & (1 << WEAPON_SHOTGUN))) { g_player[i].activeWeapon = WEAPON_SHOTGUN; SendCurWeapon(i); }
	else if (!strcmp(cmd, "weapon_gauss") && (e->v.weapons & (1 << WEAPON_GAUSS)))
	{
		g_player[i].activeWeapon = WEAPON_GAUSS;
		g_player[i].gaussInAttack = 0;	// switching drops a charge
		SendCurWeapon(i);
	}
}

static void Game_ClientKill(edict_t *e) { e->v.health = 0; e->v.deadflag = DEAD_DEAD; }

static void Kill(int victim, int killer)
{
	edict_t *v = &g_edicts[victim];
	v->v.health = 0;
	v->v.deadflag = DEAD_DEAD;
	v->v.solid = SOLID_NOT;
	v->v.takedamage = DAMAGE_NO;
	g_player[victim].deathTime = g_time;
	g_player[victim].deaths++;
	if (killer) g_player[killer].kills++;

	E_MessageBegin(MSG_ALL, MSG_DEATHMSG, nullptr, nullptr);
	E_WriteByte(killer);
	E_WriteByte(victim);
	E_WriteString("9mmAR");
	E_MessageEnd();
}

// ---------------------------------------------------------------------------
// monsters ("monsters" and "amxx" modes)
// ---------------------------------------------------------------------------


struct FakeMonster
{
	const char *classname;
	Vector origin;
	float yaw;
	bool attacks;		// claws players in reach
	int relation;		// what IRelationship() answers ("amxx" mode)
	bool mustSurvive;	// bots must never hit it
	int owner;			// >= 0: a projectile (hornet) fired by g_monsters[owner]
	const char *model;
	edict_t *edict;
	FakeEntity *entity;
	float respawnTime;
	float nextAttack;
	int hits, kills;
};

static std::vector<FakeMonster> g_monsters;
static bool g_monsterMode = false;
static bool g_amxxMode = false;
static int g_monsterAttacks = 0;

static void ReviveMonster(FakeMonster &m)
{
	edict_t *e = m.edict;
	e->serialnumber++;	// a new monster, as a monstermaker would make
	e->v.flags = FL_MONSTER;
	e->v.health = 40;
	e->v.max_health = 40;
	e->v.deadflag = DEAD_NO;
	e->v.takedamage = DAMAGE_AIM;
	e->v.solid = SOLID_SLIDEBOX;
	e->v.movetype = MOVETYPE_STEP;
	e->v.effects = 0;
	e->v.mins = Vector(-16, -16, 0);
	e->v.maxs = Vector(16, 16, 64);
	e->v.view_ofs = Vector(0, 0, 50);
	e->v.angles = Vector(0, m.yaw, 0);
	e->v.owner = nullptr;
	if (m.model)
	{
		e->v.model = E_AllocString(m.model);
		e->v.modelindex = 1;
	}
	if (m.owner >= 0)
	{
		// a hornet: tiny, flying, fired by its owner, and it hates players
		e->v.health = 1;
		e->v.max_health = 1;
		e->v.takedamage = DAMAGE_YES;
		e->v.solid = SOLID_BBOX;
		e->v.movetype = MOVETYPE_FLY;
		e->v.mins = Vector(-4, -4, -4);
		e->v.maxs = Vector(4, 4, 4);
		e->v.view_ofs = Vector(0, 0, 0);
		e->v.owner = g_monsters[m.owner].edict;
	}
	E_SetOrigin(e, m.origin);
}

static void SpawnMonster(const char *classname, const Vector &origin, float yaw, bool attacks, int relation, bool mustSurvive, int owner = -1, const char *model = nullptr)
{
	FakeMonster m = {};
	m.owner = owner;
	m.model = model;
	m.classname = classname;
	m.origin = origin;
	m.yaw = yaw;
	m.attacks = attacks;
	m.relation = relation;
	m.mustSurvive = mustSurvive;
	m.edict = E_CreateEntity();
	m.edict->v.classname = E_AllocString(classname);
	m.edict->v.pContainingEntity = m.edict;
	m.entity = new FakeEntity;
	m.entity->m_relation = relation;
	m.edict->pvPrivateData = m.entity;
	ReviveMonster(m);
	g_monsters.push_back(m);
}

static FakeMonster *FindMonster(edict_t *e)
{
	for (FakeMonster &m : g_monsters)
		if (m.edict == e)
			return &m;
	return nullptr;
}

static void Kill(int victim, int killer);

// a player's shot reached a monster: true if it did
static bool HitMonster(edict_t *pHit, int shooter, float dmg)
{
	FakeMonster *m = FindMonster(pHit);
	if (!m || pHit->v.deadflag != DEAD_NO)
		return false;

	g_player[shooter].shotsHit++;
	m->hits++;
	pHit->v.health -= dmg;
	pHit->v.dmg_inflictor = &g_edicts[shooter];

	if (pHit->v.health <= 0)
	{
		m->kills++;
		g_player[shooter].kills++;
		pHit->v.deadflag = DEAD_DEAD;
		pHit->v.solid = SOLID_NOT;
		pHit->v.takedamage = DAMAGE_NO;
		m->respawnTime = g_time + 5.0f;
	}
	return true;
}

static void UpdateMonsters()
{
	for (FakeMonster &m : g_monsters)
	{
		edict_t *e = m.edict;
		if (e->v.deadflag != DEAD_NO)
		{
			if (g_time >= m.respawnTime)
				ReviveMonster(m);
			continue;
		}

		if (!m.attacks || g_time < m.nextAttack)
			continue;

		// claw the first player in reach in front of us
		for (int i = 1; i <= MAX_PLAYERS; i++)
		{
			edict_t *p = &g_edicts[i];
			if (!g_player[i].inUse || p->v.deadflag != DEAD_NO)
				continue;

			Vector to = p->v.origin - (e->v.origin + Vector(0, 0, 36));
			if (to.Length() > 120.0f)
				continue;

			m.nextAttack = g_time + 1.0f;
			g_monsterAttacks++;
			E_EmitSound(e, CHAN_VOICE, "zombie/claw_strike1.wav", 1.0f, ATTN_NORM, 0, 100);
			p->v.health -= 10;
			p->v.dmg_take += 10;
			p->v.dmg_inflictor = e;
			if (p->v.health <= 0)
				Kill(i, 0);
			break;
		}
	}
}

static void FireWeapon(int i)
{
	edict_t *e = &g_edicts[i];
	PlayerState &ps = g_player[i];
	if (g_time < ps.nextFire)
		return;

	if (IsGun(ps.activeWeapon))
	{
		if (ps.clip <= 0) return;
		ps.clip--;
		ps.nextFire = g_time + 0.1f;
		SendCurWeapon(i);
	}
	else
	{
		ps.nextFire = g_time + 0.5f;
	}

	ps.shotsFired++;
	E_EmitSound(e, CHAN_WEAPON, IsGun(ps.activeWeapon) ? "weapons/hks1.wav" : "weapons/cbar_miss1.wav", 1.0f, ATTN_NORM, 0, 100);

	E_MakeVectors(e->v.v_angle + e->v.punchangle);
	Vector src = e->v.origin + e->v.view_ofs;
	float range = IsGun(ps.activeWeapon) ? 8192.0f : 48.0f;
	// a bit of spread
	Vector dir = g_globals.v_forward + g_globals.v_right * E_RandomFloat(-0.03f, 0.03f) + g_globals.v_up * E_RandomFloat(-0.03f, 0.03f);
	TraceResult tr;
	E_TraceLine(src, src + dir * range, 0, e, &tr);

	if (tr.pHit && HitMonster(tr.pHit, i, IsGun(ps.activeWeapon) ? 8.0f : 10.0f))
		return;

	if (tr.pHit && tr.pHit != &g_edicts[0])
	{
		int v = E_IndexOfEdict(tr.pHit);
		if (v >= 1 && v <= MAX_PLAYERS && tr.pHit->v.deadflag == DEAD_NO)
		{
			ps.shotsHit++;
			if (g_teamplay && tr.pHit->v.team == e->v.team)
			{
				g_teamHits++;	// friendly fire off: no damage
				return;
			}
			g_enemyHits++;
			float dmg = IsGun(ps.activeWeapon) ? 8.0f : 10.0f;
			tr.pHit->v.health -= dmg;
			tr.pHit->v.dmg_take += dmg;
			tr.pHit->v.dmg_inflictor = e;
			if (tr.pHit->v.health <= 0)
				Kill(v, i);
		}
	}
}

// secondary fire of the glock, MP5 and shotgun ("altfire" mode)
static void AltFire(int i)
{
	edict_t *e = &g_edicts[i];
	PlayerState &ps = g_player[i];
	if (g_time < ps.nextFire)
		return;

	// range to the nearest enemy (one we just killed counts: the button is
	// still down for a moment after the kill)
	float range = 1e9f;
	for (int j = 1; j <= MAX_PLAYERS; j++)
	{
		if (j == i || !g_player[j].inUse) continue;
		if (g_edicts[j].v.deadflag != DEAD_NO && g_time - g_player[j].deathTime > 0.5f) continue;
		range = std::min(range, (g_edicts[j].v.origin - e->v.origin).Length());
	}

	int w = ps.activeWeapon;
	if (w == WEAPON_MP5)
	{
		if (ps.grenades <= 0) { g_altEmpty++; ps.nextFire = g_time + 0.15f; return; }
		ps.grenades--;
		E_MessageBegin(MSG_ONE, MSG_AMMOX, nullptr, e);
		E_WriteByte(AMMO_ARGRENADES); E_WriteByte(ps.grenades);
		E_MessageEnd();
		ps.nextFire = g_time + 1.0f;
	}
	else if (w == WEAPON_SHOTGUN)
	{
		if (ps.clip <= 1) { g_altReloads++; ps.nextFire = g_time + 0.5f; return; }	// HL starts a reload
		ps.clip--;
		FireWeapon(i);
		ps.nextFire = g_time + 1.5f;
	}
	else
	{
		FireWeapon(i);
		ps.nextFire = g_time + 0.2f;
	}

	g_altUses[w]++;
	g_altMin[w] = std::min(g_altMin[w], range);
	g_altMax[w] = std::max(g_altMax[w], range);
}

// hitscan with fixed damage, used by the gauss
static void GaussShot(int i, float dmg)
{
	edict_t *e = &g_edicts[i];
	PlayerState &ps = g_player[i];
	ps.shotsFired++;
	E_MakeVectors(e->v.v_angle + e->v.punchangle);
	Vector src = e->v.origin + e->v.view_ofs;
	TraceResult tr;
	E_TraceLine(src, src + g_globals.v_forward * 8192.0f, 0, e, &tr);
	if (!tr.pHit || tr.pHit == &g_edicts[0])
		return;
	if (HitMonster(tr.pHit, i, dmg))
		return;
	int v = E_IndexOfEdict(tr.pHit);
	if (v < 1 || v > MAX_PLAYERS || tr.pHit->v.deadflag != DEAD_NO)
		return;
	ps.shotsHit++;
	if (g_teamplay && tr.pHit->v.team == e->v.team) { g_teamHits++; return; }
	g_enemyHits++;
	tr.pHit->v.health -= dmg;
	tr.pHit->v.dmg_take += dmg;
	tr.pHit->v.dmg_inflictor = e;
	if (tr.pHit->v.health <= 0)
		Kill(v, i);
}

// the charged shot (CGauss::StartFire), multiplayer timings
static void GaussStartFire(int i, bool primary, bool forced = false)
{
	PlayerState &ps = g_player[i];
	const float fullCharge = 1.5f;
	float held = g_time - ps.gaussStartCharge;
	float dmg = primary ? 20.0f : (held > fullCharge ? 200.0f : 200.0f * held / fullCharge);
	if (!primary)
	{
		g_gaussCharged++;
		g_gaussHeldSum += held;
		if (!forced) g_gaussMinHeld = std::min(g_gaussMinHeld, held);
		g_gaussMaxHeld = std::max(g_gaussMaxHeld, held);
		if (g_verbose) printf("[harness] t=%.2f %s charged shot after %.2fs (%.0f dmg)\n", g_time, STRING(g_edicts[i].v.netname), held, dmg);
	}
	GaussShot(i, dmg);
}

// CBasePlayerWeapon::ItemPostFrame for the gauss
static void GaussThink(int i, unsigned short buttons)
{
	edict_t *e = &g_edicts[i];
	PlayerState &ps = g_player[i];
	if (g_time < ps.nextAttack)
		return;

	if (buttons & IN_ATTACK2)
	{
		// CGauss::SecondaryAttack
		if (ps.gaussInAttack == 0)
		{
			if (ps.uranium <= 0) { ps.nextAttack = g_time + 0.5f; return; }
			ps.uranium--; SendUranium(i);
			ps.gaussNextAmmoBurn = g_time;
			ps.gaussInAttack = 1;
			ps.gaussIdle = g_time + 0.5f;
			ps.gaussStartCharge = g_time;
			ps.gaussAmmoStartCharge = g_time + 1.5f;
		}
		else if (ps.gaussInAttack == 1)
		{
			if (ps.gaussIdle < g_time) ps.gaussInAttack = 2;
		}
		else
		{
			if (g_time >= ps.gaussNextAmmoBurn && ps.gaussNextAmmoBurn != 1000)
			{
				ps.uranium--; SendUranium(i);
				ps.gaussNextAmmoBurn = g_time + 0.1f;
			}
			if (ps.uranium <= 0)
			{
				g_gaussForced++;
				GaussStartFire(i, false, true);
				ps.gaussInAttack = 0;
				ps.gaussIdle = g_time + 1.0f;
				ps.nextAttack = g_time + 1.0f;
				return;
			}
			if (g_time >= ps.gaussAmmoStartCharge)
				ps.gaussNextAmmoBurn = 1000;
			if (ps.gaussStartCharge < g_time - 10)
			{
				// overcharged: zap the owner
				g_gaussZaps++;
				printf("[harness] t=%.2f %s OVERCHARGED the gauss\n", g_time, STRING(e->v.netname));
				ps.gaussInAttack = 0;
				ps.gaussIdle = g_time + 1.0f;
				ps.nextAttack = g_time + 1.0f;
				e->v.health -= 50;
				if (e->v.health <= 0) Kill(i, 0);
			}
		}
	}
	else if (buttons & IN_ATTACK)
	{
		// CGauss::PrimaryAttack (a charge in progress is thrown away)
		if (g_time < ps.nextFire) return;
		if (ps.gaussInAttack != 0) g_gaussWasted++;
		if (ps.uranium < 2) { g_gaussClicks++; ps.nextAttack = g_time + 0.5f; ps.gaussInAttack = 0; return; }
		ps.uranium -= 2; SendUranium(i);
		g_gaussPrimary++;
		GaussStartFire(i, true);
		ps.gaussInAttack = 0;
		ps.gaussIdle = g_time + 1.0f;
		ps.nextAttack = g_time + 0.2f;
	}
	else
	{
		// CGauss::WeaponIdle
		if (ps.gaussIdle > g_time) return;
		if (ps.gaussInAttack != 0)
		{
			GaussStartFire(i, false);
			ps.gaussInAttack = 0;
			ps.gaussIdle = g_time + 2.0f;
		}
	}
}

// "longjump" mode movement: ground and air physics after pm_shared, enough
// to check where long jumps go. Only the world blocks movement.
static void LongJumpModeMove(int i, edict_t *e, float forwardmove, float sidemove, unsigned short buttons, float dt)
{
	PlayerState &ps = g_player[i];
	const float gravity = 800.0f;
	bool onGround = (e->v.flags & FL_ONGROUND) != 0;
	unsigned short pressed = buttons & ~ps.lastButtons;
	ps.lastButtons = buttons;

	// CBasePlayer::Jump() runs in PreThink, before the movement code: it only
	// plays the long jump animation (ACT_LEAP) if duck was already down
	bool leapAnimation = (buttons & IN_DUCK) && ps.duckTime > 0.0f;

	// PM_Duck
	// (this harness sets FL_DUCKING as soon as duck is down)
	if (pressed & IN_DUCK)
		ps.duckTime = 1.0f;
	if (!(buttons & IN_DUCK))
		ps.duckTime = 0.0f;

	if (onGround)
	{
		float maxspeed = 270.0f;
		if (e->v.flags & FL_DUCKING) maxspeed *= 0.333f;
		E_MakeVectors(Vector(0, e->v.v_angle.y, 0));
		Vector wish = g_globals.v_forward * forwardmove + g_globals.v_right * sidemove;
		wish.z = 0;
		float speed = wish.Length();
		if (speed > maxspeed) wish = wish * (maxspeed / speed);

		float prevSpeed = e->v.velocity.Length();
		e->v.velocity = Vector(wish.x, wish.y, 0);

		if (pressed & IN_JUMP)
		{
			onGround = false;

			if ((buttons & IN_DUCK) && ps.duckTime > 0.0f && prevSpeed > 50.0f)
			{
				// a jump pressed with a fresh duck, or that the bot didn't
				// mean as a long jump, gets no ACT_LEAP
				if (!leapAnimation)
					g_ljNoLeap++;

				// PM_Jump: along the view, pitch included
				E_MakeVectors(e->v.v_angle);
				e->v.velocity = Vector(g_globals.v_forward.x * 560.0f, g_globals.v_forward.y * 560.0f, sqrtf(2 * 800 * 56.0f));
				ps.inLongJump = true;
				ps.crashed = false;
				ps.longJumps++;
				g_longJumps++;

				// a jump with a visible enemy near: which side of it does it go to
				float launchYaw = e->v.v_angle.y;
				int enemy = 0;
				float enemyDist = 1500.0f;
				for (int j = 1; j <= MAX_PLAYERS; j++)
				{
					edict_t *o = &g_edicts[j];
					if (j == i || !g_player[j].inUse || o->v.deadflag != DEAD_NO)
						continue;
					float d = (o->v.origin - e->v.origin).Length2D();
					TraceResult tr;
					DoTrace(e->v.origin, o->v.origin, Vector(0, 0, 0), Vector(0, 0, 0), false, nullptr, &tr);
					if (d < enemyDist && tr.flFraction >= 1.0f)
					{
						enemyDist = d;
						enemy = j;
					}
				}

				if (enemy)
				{
					Vector to = g_edicts[enemy].v.origin - e->v.origin;
					float off = launchYaw - atan2f(to.y, to.x) * 180.0f / (float)M_PI;
					while (off > 180.0f) off -= 360.0f;
					while (off < -180.0f) off += 360.0f;

					int side = off > 0.0f ? 1 : -1;
					g_ljCombat++;
					if (side > 0) g_ljCombatLeft++; else g_ljCombatRight++;
					if (fabsf(off) < 90.0f) g_ljCombatToward++;
					if (ps.lastSide && side != ps.lastSide) g_ljCombatAlternate++;
					ps.lastSide = side;
				}
			}
			else
			{
				e->v.velocity.z = sqrtf(2 * 800 * 45.0f);
				ps.inLongJump = false;
			}
		}
	}

	// gravity in two halves around the move, like PM_AddCorrectGravity and
	// PM_FixupGravityVelocity, so the arc is exact
	bool inAir = !onGround;
	if (inAir)
		e->v.velocity.z -= 0.5f * gravity * dt;

	Vector pos = e->v.origin;
	Vector move = e->v.velocity * dt;
	for (int bump = 0; bump < 3 && move.Length() > 0.0f; bump++)
	{
		TraceResult tr;
		E_TraceHull(pos, pos + move, 1, 1, e, &tr);	// players pass through each other
		pos = tr.vecEndPos;
		if (tr.flFraction >= 1.0f)
			break;

		if (!onGround && tr.vecPlaneNormal.z >= 0.7f && e->v.velocity.z <= 0.0f)
		{
			onGround = true;
			ps.inLongJump = false;
		}
		else if (!onGround && tr.vecPlaneNormal.z < 0.7f && tr.pHit == &g_edicts[0] && ps.inLongJump && !ps.crashed)
		{
			ps.crashed = true;
			g_ljCrashes++;
			printf("[harness] %s crashed into a wall long jumping at (%.0f,%.0f,%.0f)\n", STRING(e->v.netname), pos.x, pos.y, pos.z);
		}

		move = move * (1.0f - tr.flFraction);
		move = move - tr.vecPlaneNormal * DotProduct(move, tr.vecPlaneNormal);
		e->v.velocity = e->v.velocity - tr.vecPlaneNormal * DotProduct(e->v.velocity, tr.vecPlaneNormal);
	}

	if (inAir && !onGround)
		e->v.velocity.z -= 0.5f * gravity * dt;

	// walking off a ledge
	if (onGround)
	{
		TraceResult tr;
		E_TraceHull(pos + Vector(0, 0, 2), pos - Vector(0, 0, 4), 1, 1, e, &tr);
		if (tr.flFraction >= 1.0f)
			onGround = false;
		else
		{
			pos = tr.vecEndPos;
			e->v.velocity.z = 0.0f;
			e->v.groundentity = tr.pHit;
		}
	}

	ps.duckTime = fmaxf(0.0f, ps.duckTime - dt);
	e->v.flDuckTime = ps.duckTime * 1000.0f;

	ps.distanceMoved += (pos - e->v.origin).Length2D();
	E_SetOrigin(e, pos);
	if (onGround) e->v.flags |= FL_ONGROUND;
	else { e->v.flags &= ~FL_ONGROUND; e->v.groundentity = nullptr; }

	// the pit kills
	if (pos.z < -150.0f)
	{
		if (ps.inLongJump)
		{
			g_ljPitFalls++;
			printf("[harness] %s long jumped into the pit\n", STRING(e->v.netname));
		}
		else
			g_walkPitFalls++;

		ps.inLongJump = false;
		Kill(i, 0);
	}
}

// ---------------------------------------------------------------------------
// "elevator" mode: the lift and its buttons, after CBaseDoor and CBaseButton
// ---------------------------------------------------------------------------
static edict_t *SpawnBrush(const char *classname, const Vector &mins, const Vector &maxs, const char *targetname, const char *target)
{
	edict_t *e = E_CreateEntity();
	e->v.classname = E_AllocString(classname);
	if (targetname) e->v.targetname = E_AllocString(targetname);
	if (target) e->v.target = E_AllocString(target);
	e->v.solid = SOLID_BSP;
	e->v.movetype = MOVETYPE_PUSH;
	e->v.mins = mins;		// brush entities keep world coordinates, origin 0
	e->v.maxs = maxs;
	e->v.size = maxs - mins;
	e->v.origin = Vector(0, 0, 0);
	e->v.absmin = mins - Vector(1, 1, 1);	// the engine pads the box by one unit
	e->v.absmax = maxs + Vector(1, 1, 1);
	return e;
}

static bool OnLift(edict_t *p)
{
	if (!g_lift || p->v.deadflag != DEAD_NO || !(p->v.flags & FL_ONGROUND))
		return false;

	Vector lmins = g_lift->v.origin + g_lift->v.mins, lmaxs = g_lift->v.origin + g_lift->v.maxs;
	Vector pmins, pmaxs;
	PlayerBox(p, pmins, pmaxs);
	return pmins.x < lmaxs.x && pmaxs.x > lmins.x && pmins.y < lmaxs.y && pmaxs.y > lmins.y && fabsf(pmins.z - lmaxs.z) < 2.0f;
}

static void LiftGo(int state)
{
	g_liftState = state;
	g_lift->v.velocity = Vector(0, 0, state == LIFT_UP ? g_liftSpeed : -g_liftSpeed);
}

static void UpdateLift(float dt)
{
	if (!g_lift)
		return;

	if (g_liftState == LIFT_TOP && g_time >= g_liftReturnTime)
		LiftGo(LIFT_DOWN);

	if (g_liftState != LIFT_UP && g_liftState != LIFT_DOWN)
		return;

	float z = g_lift->v.origin.z;
	float target = g_liftState == LIFT_UP ? g_liftTravel : 0.0f;
	float newZ = g_liftState == LIFT_UP ? fminf(target, z + g_liftSpeed * dt) : fmaxf(target, z - g_liftSpeed * dt);
	float dz = newZ - z;

	bool riders[MAX_PLAYERS + 1] = {};
	for (int i = 1; i <= MAX_PLAYERS; i++)
		riders[i] = g_player[i].inUse && OnLift(&g_edicts[i]);

	// CBaseDoor::Blocked: someone under a lift coming down sends it back up
	if (dz < 0.0f)
	{
		Vector lmins = g_lift->v.mins + Vector(0, 0, newZ), lmaxs = g_lift->v.maxs + Vector(0, 0, newZ);
		for (int i = 1; i <= MAX_PLAYERS; i++)
		{
			edict_t *p = &g_edicts[i];
			if (!g_player[i].inUse || riders[i] || p->v.deadflag != DEAD_NO)
				continue;
			Vector pmins, pmaxs;
			PlayerBox(p, pmins, pmaxs);
			if (pmins.x < lmaxs.x && pmaxs.x > lmins.x && pmins.y < lmaxs.y && pmaxs.y > lmins.y && pmins.z < lmaxs.z && pmaxs.z > lmins.z)
			{
				g_liftBlocked++;
				LiftGo(LIFT_UP);
				return;
			}
		}
	}

	g_lift->v.origin.z = newZ;
	g_lift->v.absmin.z += dz;
	g_lift->v.absmax.z += dz;

	// the pusher carries whoever stands on it
	for (int i = 1; i <= MAX_PLAYERS; i++)
	{
		if (!riders[i]) continue;
		edict_t *p = &g_edicts[i];
		E_SetOrigin(p, p->v.origin + Vector(0, 0, dz));
	}

	if (newZ == target)
	{
		g_lift->v.velocity = Vector(0, 0, 0);
		int count = 0;
		for (int i = 1; i <= MAX_PLAYERS; i++)
		{
			if (!riders[i]) continue;
			count++;
			if (g_liftState == LIFT_UP) g_player[i].rodeUp = true;
		}

		if (g_liftState == LIFT_UP)
		{
			g_liftRidesUp += count;
			g_liftState = LIFT_TOP;
			g_liftReturnTime = g_time + g_liftWait;
		}
		else
		{
			g_liftRidesDown += count;
			g_liftState = LIFT_BOTTOM;
		}

		if (count)
			printf("[harness] t=%.1f lift reached the %s with %d rider(s)\n", g_time, g_liftState == LIFT_TOP ? "top" : "bottom", count);
	}
}

// CBasePlayer::PlayerUse: the usable entity in a 64 unit sphere most in front of the view
static void PlayerUse(edict_t *p)
{
	E_MakeVectors(p->v.v_angle);
	edict_t *best = nullptr;
	float bestDot = 0.7f;	// VIEW_FIELD_NARROW
	for (int i = MAX_PLAYERS + 1; i < g_numEdicts; i++)
	{
		edict_t *b = &g_edicts[i];
		if (b->free || strcmp(STRING(b->v.classname), "func_button"))
			continue;

		Vector center = (b->v.absmin + b->v.absmax) * 0.5f;
		if ((center - p->v.origin).Length() > 64.0f)
			continue;

		Vector los = center - (p->v.origin + p->v.view_ofs);
		Vector half = b->v.size * 0.5f;
		// UTIL_ClampVectorToBox: aim at the nearest corner of the box
		for (int k = 0; k < 3; k++)
		{
			if (los[k] > half[k]) los[k] -= half[k];
			else if (los[k] < -half[k]) los[k] += half[k];
			else los[k] = 0.0f;
		}
		los = los.Normalize();
		float dot = DotProduct(los, g_globals.v_forward);
		if (dot > bestDot)
		{
			bestDot = dot;
			best = b;
		}
	}

	if (!best)
		return;

	g_liftPresses++;

	// CBaseDoor::Use: a door that returns by itself only answers at the bottom
	if (g_liftState == LIFT_BOTTOM)
	{
		bool isCall = best->v.absmin.z > 100.0f;
		if (isCall) g_liftCalls++;
		printf("[harness] t=%.1f %s pressed the %s button: lift goes up\n", g_time, STRING(p->v.netname), isCall ? "top" : "bottom");
		LiftGo(LIFT_UP);
	}
}

// "usedoors" mode: CBasePlayer::PlayerUse for doors and buttons. The engine's
// sphere search measures to the entity's box.
static void PlayerUseDoors(edict_t *p)
{
	E_MakeVectors(p->v.v_angle);
	OpenDoor *best = nullptr;
	bool bestIsButton = false;
	float bestDot = 0.7f;
	for (OpenDoor &d : g_openDoors)
	{
		for (edict_t *e : { d.e, d.button })
		{
			if (!e || (e == d.e && !(e->v.spawnflags & 256)))
				continue;

			Vector delta, los;
			Vector center = (e->v.absmin + e->v.absmax) * 0.5f, half = e->v.size * 0.5f;
			for (int k = 0; k < 3; k++)
			{
				delta[k] = p->v.origin[k] - fmaxf(e->v.absmin[k], fminf(p->v.origin[k], e->v.absmax[k]));
				los[k] = center[k] - (p->v.origin[k] + p->v.view_ofs[k]);
				if (los[k] > half[k]) los[k] -= half[k];
				else if (los[k] < -half[k]) los[k] += half[k];
				else los[k] = 0.0f;
			}
			float dot = DotProduct(los.Normalize(), g_globals.v_forward);
			if (delta.Length() > 64.0f || dot <= bestDot)
				continue;

			bestDot = dot;
			best = &d;
			bestIsButton = e == d.button;
		}
	}

	if (!best)
	{
		g_doorDenied++;
		return;
	}

	if (best->state != 0)
		return;

	best->state = 1;
	best->opened++;
	printf("[harness] t=%.1f %s opened door '%s' with %s\n", g_time, STRING(p->v.netname), best->name, bestIsButton ? "its button" : "+use");
}

static void UpdateUseDoors(float dt)
{
	for (OpenDoor &d : g_openDoors)
	{
		if (!d.e)
			continue;

		if (d.state == 2 && g_time >= d.shutTime)
			d.state = 3;

		float x = d.e->v.origin.x, open = -(d.maxs.x - d.mins.x - 4.0f);
		float next = x;
		if (d.state == 1) next = fmaxf(open, x - 100.0f * dt);
		if (d.state == 3) next = fminf(0.0f, x + 100.0f * dt);

		for (int i = 1; i <= MAX_PLAYERS; i++)
		{
			edict_t *p = &g_edicts[i];
			if (!g_player[i].inUse || p->v.deadflag != DEAD_NO)
				continue;

			Vector pos = p->v.origin, pmins, pmaxs;
			PlayerBox(p, pmins, pmaxs);

			// CBaseDoor::Blocked: open again
			if (d.state == 3 && pmins.x < d.maxs.x + next && pmaxs.x > d.mins.x + next && pmins.y < d.maxs.y && pmaxs.y > d.mins.y)
			{
				d.state = 1;
				next = x;
			}

			if (pos.x > d.roomMins.x && pos.x < d.roomMaxs.x && pos.y > d.roomMins.y && pos.y < d.roomMaxs.y)
				d.roomTime += dt;
			else if (d.state == 0 && pmins.x < d.maxs.x && pmaxs.x > d.mins.x && pmins.y < d.maxs.y + 4.0f && pmaxs.y > d.mins.y - 4.0f)
				d.stallTime += dt;
		}

		d.e->v.origin.x = next;
		d.e->v.absmin.x += next - x;
		d.e->v.absmax.x += next - x;
		if (d.state == 1 && next == open) { d.state = 2; d.shutTime = g_time + 4.0f; }
		if (d.state == 3 && next == 0.0f) d.state = 0;
		d.e->v.velocity = Vector(d.state == 1 ? -100.0f : d.state == 3 ? 100.0f : 0.0f, 0, 0);
	}
}

static void E_RunPlayerMove(edict_t *e, const float *viewangles, float forwardmove, float sidemove, float upmove, unsigned short buttons, byte impulse, byte msec)
{
	int i = E_IndexOfEdict(e);
	PlayerState &ps = g_player[i];
	float dt = msec / 1000.0f;

	e->v.v_angle = viewangles;
	e->v.button = buttons;

	if (e->v.deadflag != DEAD_NO)
	{
		bool pressed = (buttons & (IN_ATTACK | IN_ATTACK2 | IN_JUMP | IN_USE)) != 0;
		if (g_time - ps.deathTime > 1.0f && pressed && !ps.attackHeld)
			SpawnPlayer(i);

		ps.attackHeld = pressed;
		return;
	}
	ps.attackHeld = (buttons & IN_ATTACK) != 0;

	// physics
	if (buttons & IN_DUCK) { e->v.flags |= FL_DUCKING; e->v.view_ofs = Vector(0, 0, 12); }
	else { e->v.flags &= ~FL_DUCKING; e->v.view_ofs = Vector(0, 0, 28); }

	if (g_elevatorMode && (buttons & IN_USE) && !ps.useHeld)
		PlayerUse(e);
	if (g_useDoorsMode && (buttons & IN_USE) && !ps.useHeld)
		PlayerUseDoors(e);
	ps.useHeld = (buttons & IN_USE) != 0;

	if (g_longJumpMode || g_elevatorMode)
	{
		LongJumpModeMove(i, e, forwardmove, sidemove, buttons, dt);
		e->v.angles = Vector(e->v.v_angle.x / -3.0f, e->v.v_angle.y, 0);
		if (e->v.deadflag != DEAD_NO)
			return;
	}
	else
	{
		float maxspeed = 270.0f;
		if (e->v.flags & FL_DUCKING) maxspeed *= 0.333f;
		E_MakeVectors(Vector(0, e->v.v_angle.y, 0));
		Vector wish = g_globals.v_forward * forwardmove + g_globals.v_right * sidemove;
		wish.z = 0;
		float speed = wish.Length();
		if (speed > maxspeed) { wish = wish * (maxspeed / speed); }
		e->v.velocity.x = wish.x;
		e->v.velocity.y = wish.y;

		Vector start = e->v.origin;
		Vector end = start + e->v.velocity * dt;
		TraceResult tr;
		E_TraceHull(start, end, 0, 1, e, &tr);
		Vector newPos = tr.vecEndPos;
		if (tr.flFraction < 1.0f)
		{
			// slide
			Vector rest = end - tr.vecEndPos;
			rest = rest - tr.vecPlaneNormal * DotProduct(rest, tr.vecPlaneNormal);
			TraceResult tr2;
			E_TraceHull(tr.vecEndPos, tr.vecEndPos + rest, 0, 1, e, &tr2);
			newPos = tr2.vecEndPos;

			if (g_plugDll.pfnTouch && tr.pHit && tr.pHit != &g_edicts[0])
				g_plugDll.pfnTouch(e, tr.pHit);
		}
		newPos.z = 36.0f;	// flat floor
		ps.distanceMoved += (newPos - e->v.origin).Length2D();
		E_SetOrigin(e, newPos);
		e->v.flags |= FL_ONGROUND;
		e->v.angles = Vector(e->v.v_angle.x / -3.0f, e->v.v_angle.y, 0);
	}

	if (buttons & IN_RELOAD && IsGun(ps.activeWeapon) && ps.clip < 50 && ps.ammo > 0)
	{
		int take = std::min(50 - ps.clip, ps.ammo);
		ps.clip += take; ps.ammo -= take;
		SendCurWeapon(i); SendAmmo(i);
	}

	if (ps.activeWeapon == WEAPON_GAUSS)
		GaussThink(i, buttons);
	else if (g_altMode && (buttons & IN_ATTACK2) && IsGun(ps.activeWeapon))
		AltFire(i);
	else if (buttons & IN_ATTACK)
		FireWeapon(i);

	UpdateItems(i, e, buttons);

	if (g_elevatorMode && ps.rodeUp && !OnLift(e) && (e->v.flags & FL_ONGROUND))
	{
		ps.rodeUp = false;
		if (e->v.origin.x > g_mezzMins.x && e->v.absmin.z > g_mezzMaxs.z - 2.0f)
		{
			g_liftArrivals++;
			printf("[harness] t=%.1f %s stepped off the lift onto the mezzanine\n", g_time, STRING(e->v.netname));
		}
	}
}

// ---------------------------------------------------------------------------
// mutil
// ---------------------------------------------------------------------------
static qboolean M_CallGameEntity(plid_t, const char *entStr, entvars_t *pev) { pev->classname = E_AllocString(entStr); return TRUE; }
static int M_GetUserMsgID(plid_t, const char *name, int *size)
{
	if (size) *size = -1;
	if (!strcmp(name, "WeaponList")) return MSG_WEAPONLIST;
	if (!strcmp(name, "CurWeapon")) return MSG_CURWEAPON;
	if (!strcmp(name, "AmmoX")) return MSG_AMMOX;
	if (!strcmp(name, "DeathMsg")) return MSG_DEATHMSG;
	if (!strcmp(name, "SayText")) return MSG_SAYTEXT;
	if (!strcmp(name, "TextMsg")) return MSG_TEXTMSG;
	return 0;
}
static void M_Log(plid_t, const char *fmt, ...) { va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap); printf("\n"); }

// ---------------------------------------------------------------------------
// main
// ---------------------------------------------------------------------------
// "doors" mode: watch the bots around the secret door, and open it on time
static void UpdateDoors(float dt)
{
	if (!g_secretDoor)
		return;

	if (!g_doorOpened && g_doorOpenTime > 0.0f && g_time >= g_doorOpenTime)
	{
		// CBaseDoor::DoorGoUp, all at once: slide it into the west wall
		g_doorOpened = true;
		Vector move(g_doorMaxs.x - g_doorMins.x - 4.0f, 0, 0);
		move = move * -1.0f;
		g_secretDoor->v.origin = g_secretDoor->v.origin + move;
		g_secretDoor->v.absmin = g_secretDoor->v.absmin + move;
		g_secretDoor->v.absmax = g_secretDoor->v.absmax + move;
		printf("[harness] t=%.1f the secret door opens\n", g_time);
	}

	for (int i = 1; i <= MAX_PLAYERS; i++)
	{
		if (!g_player[i].inUse)
			continue;

		edict_t *e = &g_edicts[i];
		Vector pos = e->v.origin;
		bool alive = e->v.deadflag == DEAD_NO;

		if (alive && pos.x > g_roomMins.x && pos.x < g_roomMaxs.x && pos.y > g_roomMins.y && pos.y < g_roomMaxs.y)
		{
			if (g_doorOpened) g_roomTimeOpen += dt;
			else g_roomTimeShut += dt;
		}

		// pressed against the shut door, from the outside
		bool atDoor = pos.x > g_doorMins.x && pos.x < g_doorMaxs.x && pos.y > g_doorMaxs.y && pos.y < g_doorMaxs.y + 24.0f;
		if (alive && !g_doorOpened && atDoor)
			g_doorStallTime += dt;
	}
}

static void RunFrames(float seconds, float frameTime, std::function<void()> perSecond = nullptr)
{
	int frames = (int)(seconds / frameTime);
	float nextReport = g_time + 1.0f;
	for (int f = 0; f < frames; f++)
	{
		g_time += frameTime;
		g_globals.time = g_time;
		g_globals.frametime = frameTime;

		if (g_monsterMode) UpdateMonsters();
		if (g_elevatorMode) UpdateLift(frameTime);
		if (g_doorsMode) UpdateDoors(frameTime);
		if (g_useDoorsMode) UpdateUseDoors(frameTime);
		if (g_plugDll.pfnStartFrame) { g_metaGlobals.mres = MRES_IGNORED; g_plugDll.pfnStartFrame(); }
		E_ServerExecute();

		if (perSecond && g_time >= nextReport) { nextReport += 1.0f; perSecond(); }
	}
}

// ---------------------------------------------------------------------------
// AMX Mod X stand-in: module loading and a gamedata with three offsets
// ---------------------------------------------------------------------------
class FakeGameConfig : public IGameConfig
{
public:
	bool GetOffset(const char *key, TypeDescription *value) override
	{
		value->reset();
		value->fieldType = FieldType::FIELD_INTEGER;
		if (!strcmp(key, "base")) { value->fieldOffset = 0; return true; }
		if (!strcmp(key, "classify")) { value->fieldOffset = 1; return true; }
		if (!strcmp(key, "irelationship")) { value->fieldOffset = 2; return true; }
		return false;
	}
	bool GetOffsetByClass(const char *, const char *, TypeDescription *) override { return false; }
	const char *GetKeyValue(const char *) override { return nullptr; }
	bool GetMemSig(const char *, void **) override { return false; }
	bool GetAddress(const char *, void **) override { return false; }
};

class FakeGameConfigManager : public IGameConfigManager
{
public:
	bool LoadGameConfigFile(const char *file, IGameConfig **pConfig, char *error, size_t maxlength) override
	{
		m_loads++;
		if (strcmp(file, "common.games")) { snprintf(error, maxlength, "no such file"); return false; }
		*pConfig = &m_config;
		return true;
	}
	void CloseGameConfigFile(IGameConfig *) override { m_closes++; }
	void AddUserConfigHook(const char *, ITextListener_SMC *) override {}
	void RemoveUserConfigHook(const char *, ITextListener_SMC *) override {}

	FakeGameConfig m_config;
	int m_loads = 0, m_closes = 0;
};

static FakeGameConfigManager g_fakeConfigManager;
static IGameConfigManager *Amxx_GetConfigManager() { return &g_fakeConfigManager; }
static void Amxx_PrintSrvConsole(const char *fmt, ...)
{
	va_list ap; va_start(ap, fmt); vprintf(fmt, ap); va_end(ap);
}
static void *Amxx_ReqFnptr(const char *name)
{
	if (!strcmp(name, "GetConfigManager")) return (void *)Amxx_GetConfigManager;
	if (!strcmp(name, "PrintSrvConsole")) return (void *)Amxx_PrintSrvConsole;
	return nullptr;
}

struct LoadedPlugin
{
	void *handle = nullptr;
	void (*give)(enginefuncs_t *, globalvars_t *) = nullptr;
	int (*query)(const char *, plugin_info_t **, mutil_funcs_t *) = nullptr;
	int (*attach)(PLUG_LOADTIME, META_FUNCTIONS *, meta_globals_t *, gamedll_funcs_t *) = nullptr;
	int (*detach)(PLUG_LOADTIME, PL_UNLOAD_REASON) = nullptr;
	int (*amxxQuery)(int *, amxx_module_info_s *) = nullptr;
	int (*amxxAttach)(PFN_REQ_FNPTR) = nullptr;
	int (*amxxDetach)() = nullptr;
};

static bool OpenPlugin(const char *path, LoadedPlugin &pl)
{
	pl.handle = dlopen(path, RTLD_NOW);
	if (!pl.handle) { printf("dlopen failed: %s\n", dlerror()); return false; }

	pl.give = (void (*)(enginefuncs_t *, globalvars_t *))dlsym(pl.handle, "GiveFnptrsToDll");
	pl.query = (int (*)(const char *, plugin_info_t **, mutil_funcs_t *))dlsym(pl.handle, "Meta_Query");
	pl.attach = (int (*)(PLUG_LOADTIME, META_FUNCTIONS *, meta_globals_t *, gamedll_funcs_t *))dlsym(pl.handle, "Meta_Attach");
	pl.detach = (int (*)(PLUG_LOADTIME, PL_UNLOAD_REASON))dlsym(pl.handle, "Meta_Detach");
	pl.amxxQuery = (int (*)(int *, amxx_module_info_s *))dlsym(pl.handle, "AMXX_Query");
	pl.amxxAttach = (int (*)(PFN_REQ_FNPTR))dlsym(pl.handle, "AMXX_Attach");
	pl.amxxDetach = (int (*)())dlsym(pl.handle, "AMXX_Detach");

	if (!pl.give || !pl.query || !pl.attach || !pl.detach || !pl.amxxQuery || !pl.amxxAttach || !pl.amxxDetach)
	{
		printf("missing exports\n");
		return false;
	}
	return true;
}

static bool HasHooks(const META_FUNCTIONS &mf)
{
	return mf.pfnGetEntityAPI2 || mf.pfnGetEntityAPI2_Post || mf.pfnGetEngineFunctions || mf.pfnGetEngineFunctions_Post;
}

// Metamod side of a load; AMX Mod X wraps it in AMXX_Query/AMXX_Attach
static int MetaLoad(LoadedPlugin &pl, META_FUNCTIONS &mf)
{
	pl.give(&g_eng, &g_globals);
	plugin_info_t *info = nullptr;
	pl.query(META_INTERFACE_VERSION, &info, &g_mutil);
	printf("[harness] plugin: %s %s (%s)\n", info->name, info->version, info->logtag);
	memset(&mf, 0, sizeof(mf));
	return pl.attach(PT_STARTUP, &mf, &g_metaGlobals, &g_gameDllFuncs);
}

static bool AmxxLoad(LoadedPlugin &pl, META_FUNCTIONS &mf)
{
	int ver = AMXX_INTERFACE_VERSION;
	amxx_module_info_s info = {};
	if (pl.amxxQuery(&ver, &info) != AMXX_OK) { printf("[harness] AMXX_Query failed\n"); return false; }
	printf("[harness] module: %s %s library=%s\n", info.name, info.version, info.library);
	if (!MetaLoad(pl, mf)) { printf("[harness] Meta_Attach failed\n"); return false; }
	if (pl.amxxAttach(Amxx_ReqFnptr) != AMXX_OK) { printf("[harness] AMXX_Attach failed\n"); return false; }
	return true;
}

// "dual": two copies (a Metamod plugin and an AMXX module) in one process
static int RunDualLoadTest(const char *plugin)
{
	std::string copy = std::string(plugin) + ".amxx_copy.so";
	std::string cmd = "cp '" + std::string(plugin) + "' '" + copy + "'";
	if (system(cmd.c_str()) != 0) { printf("[harness] couldn't copy the plugin\n"); return 1; }

	LoadedPlugin a, b;
	if (!OpenPlugin(plugin, a) || !OpenPlugin(copy.c_str(), b)) return 1;
	if (a.handle == b.handle) { printf("[harness] the copy shares the first one's image\n"); return 1; }

	bool pass = true;
	auto check = [&](bool ok, const char *what) { printf("[harness] %s: %s\n", what, ok ? "ok" : "FAILED"); pass = pass && ok; };

	META_FUNCTIONS mfA, mfB, mfA2;
	check(MetaLoad(a, mfA) && HasHooks(mfA), "first copy (Metamod plugin) runs");
	check(AmxxLoad(b, mfB) && !HasHooks(mfB), "second copy (AMXX module) stays idle");
	check(g_fakeConfigManager.m_loads == 0, "idle module doesn't read gamedata");
	check(MetaLoad(a, mfA2) && !HasHooks(mfA2), "attaching the running copy again does nothing");

	b.amxxDetach();
	b.detach(PT_ANYTIME, PNL_CMD_FORCED);
	a.detach(PT_ANYTIME, PNL_CMD_FORCED);	// the idle second attach
	check(getenv("TSUGIBOT_RUNNING_INSTANCE") != nullptr, "running copy survives its idle attach's unload");
	a.detach(PT_ANYTIME, PNL_CMD_FORCED);
	check(getenv("TSUGIBOT_RUNNING_INSTANCE") == nullptr, "claim released on unload");

	META_FUNCTIONS mfB2;
	check(MetaLoad(b, mfB2) && HasHooks(mfB2), "the other copy can run after the first unloads");
	b.detach(PT_ANYTIME, PNL_CMD_FORCED);

	remove(copy.c_str());
	printf("[harness] RESULT: %s\n", pass ? "PASS" : "FAIL");
	return pass ? 0 : 3;
}

int main(int argc, char **argv)
{
	const char *plugin = argc > 1 ? argv[1] : "./tsugibot_mm_i386.so";
	g_verbose = getenv("HARNESS_VERBOSE") != nullptr;
	srand(getenv("HARNESS_SEED") ? atoi(getenv("HARNESS_SEED")) : 1234);

	mkdir(g_gameDir.c_str(), 0755);
	mkdir((g_gameDir + "/maps").c_str(), 0755);

	g_longJumpMode = argc > 2 && !strcmp(argv[2], "longjump");
	g_elevatorMode = argc > 2 && !strcmp(argv[2], "elevator");
	g_doorsMode = argc > 2 && !strcmp(argv[2], "doors");
	g_useDoorsMode = argc > 2 && !strcmp(argv[2], "usedoors");
	if (g_doorsMode || g_useDoorsMode)
		setenv("HARNESS_TIME", "180", 0);	// time to wander off, and to find the way in once it opens

	BuildWorld();
	BuildEngineTable();
	E_CVarRegister(&g_cvGravity);

	memset(&g_globals, 0, sizeof(g_globals));
	g_globals.maxClients = MAX_PLAYERS;
	g_globals.maxEntities = MAX_EDICTS;
	g_globals.pStringBase = nullptr;
	g_globals.time = g_time;
	g_globals.mapname = E_AllocString("harness_box");
	g_globals.deathmatch = 1;

	memset(g_edicts, 0, sizeof(g_edicts));
	g_edicts[0].v.classname = E_AllocString("worldspawn");
	for (int i = 1; i < MAX_EDICTS; i++) g_edicts[i].free = (i > MAX_PLAYERS);
	g_numEdicts = MAX_PLAYERS + 1;

	// spawn points
	Vector spawns[] = { Vector(-800, -800, 36), Vector(800, 800, 36), Vector(-800, 800, 36), Vector(800, -800, 36) };
	for (auto &s : spawns)
	{
		edict_t *e = E_CreateEntity();
		e->v.classname = E_AllocString("info_player_deathmatch");
		E_SetOrigin(e, s);
		g_spawns.push_back(s);
	}

	if (g_elevatorMode)
	{
		edict_t *e = E_CreateEntity();
		e->v.classname = E_AllocString("info_player_deathmatch");
		E_SetOrigin(e, Vector(700, -700, 196));
		g_spawns.push_back(Vector(700, -700, 196));
	}

	if (getenv("HARNESS_UPPER"))
	{
		edict_t *e = E_CreateEntity();
		e->v.classname = E_AllocString("info_player_start");
		E_SetOrigin(e, Vector(650, -650, 172));
		g_spawns.push_back(Vector(650, -650, 172));
	}

	if (getenv("HARNESS_ISLAND"))
	{
		edict_t *e = E_CreateEntity();
		e->v.classname = E_AllocString("info_player_start");
		E_SetOrigin(e, Vector(-250, -850, 36));
	}

	// game dll
	memset(&g_gameDll, 0, sizeof(g_gameDll));
	g_gameDll.pfnClientConnect = Game_ClientConnect;
	g_gameDll.pfnClientPutInServer = Game_ClientPutInServer;
	g_gameDll.pfnClientDisconnect = Game_ClientDisconnect;
	g_gameDll.pfnClientCommand = Game_ClientCommand;
	g_gameDll.pfnClientKill = Game_ClientKill;

	// mutil
	memset(&g_mutil, 0, sizeof(g_mutil));
	g_mutil.pfnLogConsole = M_Log;
	g_mutil.pfnLogMessage = M_Log;
	g_mutil.pfnLogError = M_Log;
	g_mutil.pfnLogDeveloper = M_Log;
	g_mutil.pfnCallGameEntity = M_CallGameEntity;
	g_mutil.pfnGetUserMsgID = M_GetUserMsgID;

	const char *mode = argc > 2 ? argv[2] : "full";

	if (!strcmp(mode, "dual"))
		return RunDualLoadTest(plugin);

	g_monsterMode = !strcmp(mode, "monsters") || !strcmp(mode, "amxx");
	g_amxxMode = !strcmp(mode, "amxx");

	LoadedPlugin pl;
	if (!OpenPlugin(plugin, pl))
		return 1;

	META_FUNCTIONS mf;
	if (g_amxxMode)
	{
		if (!AmxxLoad(pl, mf)) return 1;
	}
	else if (!MetaLoad(pl, mf)) { printf("attach failed\n"); return 1; }

	int ver = INTERFACE_VERSION;
	if (mf.pfnGetEntityAPI2) mf.pfnGetEntityAPI2(&g_plugDll, &ver);
	ver = INTERFACE_VERSION;
	if (mf.pfnGetEntityAPI2_Post) mf.pfnGetEntityAPI2_Post(&g_plugDllPost, &ver);
	ver = ENGINE_INTERFACE_VERSION;
	if (mf.pfnGetEngineFunctions) mf.pfnGetEngineFunctions(&g_plugEng, &ver);
	ver = ENGINE_INTERFACE_VERSION;
	if (mf.pfnGetEngineFunctions_Post) mf.pfnGetEngineFunctions_Post(&g_plugEngPost, &ver);

	// map start (no nav file yet)
	remove((g_gameDir + "/maps/harness_box.nav").c_str());
	if (g_plugDll.pfnSpawn) g_plugDll.pfnSpawn(&g_edicts[0]);
	if (g_elevatorMode)
	{
		// the lift: 128x128x16 sitting flush with the floor, moving up its
		// own height less a lip of -146, i.e. 160 units, to the mezzanine
		auto keyValue = [](edict_t *e, const char *cls, const char *key, const char *value)
		{
			KeyValueData kvd = { (char *)cls, (char *)key, (char *)value, 0 };
			if (g_plugDll.pfnKeyValue) g_plugDll.pfnKeyValue(e, &kvd);
		};
		g_lift = SpawnBrush("func_door", Vector(172, -1024, -16), Vector(300, -896, 0), "lift1", nullptr);
		g_lift->v.movedir = Vector(0, 0, 1);
		keyValue(g_lift, "func_door", "lip", "-146");
		keyValue(g_lift, "func_door", "wait", "3");
		// buttons on the south wall: beside the lift at the bottom, and on the mezzanine
		SpawnBrush("func_button", Vector(132, -1024, 40), Vector(160, -1020, 64), nullptr, "lift1");
		SpawnBrush("func_button", Vector(312, -1024, 196), Vector(340, -1020, 220), nullptr, "lift1");
	}
	if (g_doorsMode)
	{
		// the key values reach the plugin the way the engine hands them to the game
		auto keyValue = [](edict_t *e, const char *cls, const char *key, const char *value)
		{
			KeyValueData kvd = { (char *)cls, (char *)key, (char *)value, 0 };
			if (g_plugDll.pfnKeyValue) g_plugDll.pfnKeyValue(e, &kvd);
		};
		auto door = [&](const Vector &mins, const Vector &maxs, const char *name)
		{
			edict_t *e = SpawnBrush("func_door", mins, maxs, name, nullptr);
			e->v.movedir = Vector(-1, 0, 0);
			keyValue(e, "func_door", "classname", "func_door");
			keyValue(e, "func_door", "targetname", name);
			keyValue(e, "func_door", "angle", "180");
			keyValue(e, "func_door", "speed", "100");
			return e;
		};

		// nothing names "secret_door": it never opens
		g_secretDoor = door(g_doorMins, g_doorMaxs, "secret_door");

		// a button opens this one
		door(Vector(400, 300, 0), Vector(412, 380, 128), "door_button");
		edict_t *b = SpawnBrush("func_button", Vector(440, 300, 40), Vector(444, 320, 64), nullptr, "door_button");
		keyValue(b, "func_button", "classname", "func_button");
		keyValue(b, "func_button", "target", "door_button");

		// a multi_manager fires this one (its keys are the names it fires)
		door(Vector(400, -380, 0), Vector(412, -300, 128), "door_mm");
		edict_t *mm = E_CreateEntity();
		mm->v.classname = E_AllocString("multi_manager");
		mm->v.targetname = E_AllocString("mm1");
		keyValue(mm, "multi_manager", "classname", "multi_manager");
		keyValue(mm, "multi_manager", "targetname", "mm1");
		keyValue(mm, "multi_manager", "door_mm", "0.5");
		keyValue(mm, "multi_manager", "door_mm#1", "2");
	}
	if (g_useDoorsMode)
	{
		auto keyValue = [](edict_t *e, const char *key, const char *value)
		{
			KeyValueData kvd = { (char *)STRING(e->v.classname), (char *)key, (char *)value, 0 };
			if (g_plugDll.pfnKeyValue) g_plugDll.pfnKeyValue(e, &kvd);
		};
		for (OpenDoor &d : g_openDoors)
		{
			bool useOnly = !strcmp(d.name, "use");
			d.e = SpawnBrush("func_door", d.mins, d.maxs, useOnly ? nullptr : d.name, nullptr);
			d.e->v.movedir = Vector(-1, 0, 0);
			if (useOnly) { d.e->v.spawnflags = 256; continue; }

			keyValue(d.e, "targetname", d.name);
			// on the pillar's north side, or behind the wall in the north west
			d.button = !strcmp(d.name, "seen")
				? SpawnBrush("func_button", Vector(-110, 128, 40), Vector(-90, 132, 64), nullptr, d.name)
				: SpawnBrush("func_button", Vector(-604, 840, 40), Vector(-600, 860, 64), nullptr, d.name);
			keyValue(d.button, "target", d.name);
		}
	}
	if (g_plugDllPost.pfnServerActivate) g_plugDllPost.pfnServerActivate(g_edicts, g_numEdicts, MAX_PLAYERS);

	if (!strcmp(mode, "team"))
	{
		g_teamplay = true;
		g_cvTeamplay.string = (char *)"1";
		E_CVarRegister(&g_cvTeamplay);
	}

	Console("tsugibot_about");

	// HARNESS_DEBUG=n sets tsugibot_debug (2 prints every bot's debug lines)
	if (getenv("HARNESS_DEBUG"))
	{
		char cmd[64]; snprintf(cmd, sizeof cmd, "tsugibot_debug %s", getenv("HARNESS_DEBUG"));
		Console(cmd);
	}

	// HARNESS_GAMEKIND=arena|tactical|coop forces a game kind (default: auto)
	if (getenv("HARNESS_GAMEKIND"))
	{
		char cmd[64]; snprintf(cmd, sizeof cmd, "tsugibot_gamekind %s", getenv("HARNESS_GAMEKIND"));
		Console(cmd);
	}

	// 1) nav generation: adding a bot with no nav file starts generation
	Console("tsugibot_add");
	RunFrames(600.0f, 0.05f);	// generation is time-sliced

	struct stat st;
	bool navOk = stat((g_gameDir + "/maps/harness_box.nav").c_str(), &st) == 0;
	printf("[harness] nav file: %s (%ld bytes)\n", navOk ? "written" : "MISSING", navOk ? (long)st.st_size : 0L);
	if (!navOk) return 2;

	if (!strcmp(mode, "nav"))
		return 0;

	// everyone fights with a gauss: bots should charge it, and never overcharge
	if (!strcmp(mode, "gauss"))
		g_gaussMode = true;

	// bots should use each weapon's secondary fire at the right range only
	if (!strcmp(mode, "altfire"))
		g_altMode = true;

	if (!strcmp(mode, "items"))
	{
		// one bot alone with items and chargers: it should collect them, battery first
		g_itemsMode = true;
		SpawnItem("item_healthkit", Vector(-300, -500, 0));
		SpawnItem("item_battery", Vector(400, 450, 0));
		SpawnItem("ammo_9mmclip", Vector(300, -500, 0));
		SpawnItem("weapon_9mmAR", Vector(-450, 700, 0));
		SpawnCharger("func_recharge", Vector(-1028, -232, 32), Vector(-1020, -200, 80), 30);
		SpawnCharger("func_healthcharger", Vector(-1028, 200, 32), Vector(-1020, 232, 80), 50);
	}

	if (g_monsterMode)
	{
		// R_AL -2, R_NO 0, R_DL 1, R_HT 2 (only "amxx" mode asks)
		SpawnMonster("monster_alien_grunt", Vector(-700, -200, 0), 0.0f, true, 2, false, -1, "models/fake_tall.mdl");
		SpawnMonster("monster_houndeye", Vector(700, 200, 0), 180.0f, true, 1, false);
		SpawnMonster("monster_zombie", Vector(200, -700, 0), 90.0f, true, 1, false);
		// friends: never to be shot
		SpawnMonster("monster_scientist", Vector(-200, 700, 0), 270.0f, false, -2, true);
		SpawnMonster("monster_barney", Vector(900, 500, 0), 225.0f, false, -2, true);
		// the alien grunt's hornets, hovering and facing the room: the game
		// says they hate players, but they're projectiles, never targets.
		// One by its stock classname, one only by what it is.
		SpawnMonster("hornet", Vector(-850, 850, 48), 315.0f, false, 1, true, 0);
		SpawnMonster("monster_test_stinger", Vector(850, -850, 48), 135.0f, false, 1, true, 0);

		if (g_amxxMode)
		{
			// the game says it's an ally: the safe logic alone would shoot it once it sees the bot
			SpawnMonster("monster_alien_slave", Vector(-300, -900, 0), 90.0f, false, -2, true);
			// the game says it hates players: attacked even though it faces the wall and never sees anyone
			SpawnMonster("monster_bullchicken", Vector(300, 900, 0), 90.0f, false, 2, false);
		}
	}

	// 2) bots: free for all
	{
		char q[64]; snprintf(q, sizeof q, "tsugibot_quota %s", getenv("HARNESS_BOTS") ? getenv("HARNESS_BOTS") : ((g_itemsMode || g_monsterMode || g_elevatorMode || g_useDoorsMode) ? "1" : "4"));
		Console(q);
	}
	RunFrames(3.0f, 0.02f);

	// the secret door opens halfway through the match
	if (g_doorsMode)
		g_doorOpenTime = g_time + (getenv("HARNESS_TIME") ? atof(getenv("HARNESS_TIME")) : 120.0f) * 0.5f;

	int bots = 0;
	for (int i = 1; i <= MAX_PLAYERS; i++) if (g_player[i].inUse) bots++;
	printf("[harness] players in game: %d\n", bots);

	RunFrames(!strcmp(mode, "cmds") ? 10.0f : (getenv("HARNESS_TIME") ? atof(getenv("HARNESS_TIME")) : 120.0f), 0.02f, [&]()
	{
		static int lastReport = -1;
		int interval = getenv("HARNESS_INTERVAL") ? atoi(getenv("HARNESS_INTERVAL")) : 20;
		if ((int)g_time % interval != 0 || (int)g_time == lastReport) return;
		lastReport = (int)g_time;
		static float lastMoved[MAX_PLAYERS + 1];
		printf("[harness] t=%.0f", g_time);
		for (int i = 1; i <= MAX_PLAYERS; i++)
		{
			if (!g_player[i].inUse) continue;
			edict_t *e = &g_edicts[i];
			printf(" | %s +%.0f", STRING(e->v.netname), g_player[i].distanceMoved - lastMoved[i]);
			lastMoved[i] = g_player[i].distanceMoved;
			if (!getenv("HARNESS_LONG")) printf(" hp=%.0f pos=(%.0f,%.0f) moved=%.0f shots=%d hits=%d k=%d d=%d", e->v.health, e->v.origin.x, e->v.origin.y,
				g_player[i].distanceMoved, g_player[i].shotsFired, g_player[i].shotsHit, g_player[i].kills, g_player[i].deaths);
		}
		printf("\n");
	});

	int totalKills = 0, totalMoved = 0, totalShots = 0;
	for (int i = 1; i <= MAX_PLAYERS; i++)
	{
		if (!g_player[i].inUse) continue;
		totalKills += g_player[i].kills;
		totalMoved += (int)g_player[i].distanceMoved;
		totalShots += g_player[i].shotsFired;
	}
	printf("[harness] totals: kills=%d shots=%d distance=%d enemyHits=%d teammateHits=%d\n", totalKills, totalShots, totalMoved, g_enemyHits, g_teamHits);

	// 3) console commands and teardown
	if (!strcmp(mode, "cmds"))
	{
		const char *cmds[] = { "tsugibot_memory_usage", "tsugibot_kill", "tsugibot_add Gordon", "tsugibot_nav_save", "tsugibot_nav_load",
			"tsugibot_nav_check_consistency", "tsugibot_nav_analyze", "tsugibot_kick Gordon", "tsugibot_nav_use_place", "tsugibot_difficulty 3", "tsugibot_add" };
		for (const char *c : cmds) { Console(c); RunFrames(2.0f, 0.02f); }
		RunFrames(30.0f, 0.02f);
		int n = 0;
		for (int i = 1; i <= MAX_PLAYERS; i++) if (g_player[i].inUse) { n++; printf("[harness] in game: %s\n", STRING(g_edicts[i].v.netname)); }
	}
	Console("tsugibot_kick all");
	RunFrames(1.0f, 0.02f);
	int left = 0;
	for (int i = 1; i <= MAX_PLAYERS; i++) if (g_player[i].inUse) left++;
	printf("[harness] players after kick: %d\n", left);

	if (g_plugDll.pfnServerDeactivate) g_plugDll.pfnServerDeactivate();
	if (g_amxxMode) pl.amxxDetach();
	pl.detach(PT_ANYTIME, PNL_CMD_FORCED);
	printf("[harness] detached cleanly\n");

	bool pass = !strcmp(mode, "cmds") || (totalKills > 0 && totalMoved > 1000 && totalShots > 0);

	if (g_itemsMode)
	{
		std::string order;
		for (auto &s : g_pickLog) order += s + " ";
		printf("[harness] collected: %s\n", order.c_str());

		auto picked = [](const char *cls) { for (auto &s : g_pickLog) if (s == cls) return true; return false; };
		bool batteryFirst = !g_pickLog.empty() && g_pickLog[0] == "item_battery";
		bool armedNext = g_pickLog.size() > 1 && g_pickLog[1] == "weapon_9mmAR";
		printf("[harness] armed right after the battery: %s\n", armedNext ? "yes" : "no");
		pass = batteryFirst && armedNext && picked("item_healthkit") && picked("func_recharge") && picked("func_healthcharger");
		printf("[harness] battery first: %s, healthkit: %s, suit charger: %s, health charger: %s\n", batteryFirst ? "yes" : "no",
			picked("item_healthkit") ? "yes" : "no", picked("func_recharge") ? "yes" : "no", picked("func_healthcharger") ? "yes" : "no");
	}
	if (g_gaussMode)
	{
		printf("[harness] gauss: empty clicks with one cell=%d\n", g_gaussClicks);
		printf("[harness] gauss: charged=%d (forced by empty ammo %d) primary=%d overcharged=%d wasted charges=%d held min=%.2f avg=%.2f max=%.2f\n",
			g_gaussCharged, g_gaussForced, g_gaussPrimary, g_gaussZaps, g_gaussWasted,
			g_gaussCharged > g_gaussForced ? g_gaussMinHeld : 0.0f, g_gaussCharged ? g_gaussHeldSum / g_gaussCharged : 0.0f, g_gaussMaxHeld);

		// every charged shot the bot let go of (not forced by running dry) must be a full charge
		bool fullCharges = g_gaussCharged > g_gaussForced && g_gaussMinHeld >= 1.5f;
		// a click right after the second to last shot is fine (the trigger is
		// still down for a moment); a bot that keeps clicking isn't
		pass = pass && g_gaussClicks <= 3;
		pass = pass && g_gaussCharged > 0 && g_gaussZaps == 0 && g_gaussWasted == 0 && fullCharges;
	}
	if (g_altMode)
	{
		const char *names[8] = { "", "", "glock", "", "mp5 grenade", "shotgun double", "", "" };
		for (int w : { WEAPON_GLOCK, WEAPON_MP5, WEAPON_SHOTGUN })
			printf("[harness] alt fire %s: %d uses, range %.0f..%.0f\n", names[w], g_altUses[w], g_altUses[w] ? g_altMin[w] : 0.0f, g_altMax[w]);
		printf("[harness] alt fire with no grenades: %d, double barrel with one shell: %d\n", g_altEmpty, g_altReloads);

		// glock fast fire only up close, grenades never close enough to hurt the
		// shooter (250 radius), double barrel only point blank (ranges are 3D
		// from origin to origin, so allow some slack over the bot's 2D ranges)
		bool glockOk = g_altUses[WEAPON_GLOCK] > 0 && g_altMax[WEAPON_GLOCK] < 450.0f;
		bool grenadeOk = g_altUses[WEAPON_MP5] > 0 && g_altMin[WEAPON_MP5] >= 250.0f;
		bool shotgunOk = g_altMax[WEAPON_SHOTGUN] < 260.0f;
		pass = pass && glockOk && grenadeOk && shotgunOk && g_altEmpty == 0 && g_altReloads == 0;
	}
	if (g_monsterMode)
	{
		int hostileKills = 0, friendHits = 0;
		for (FakeMonster &m : g_monsters)
		{
			printf("[harness] %-22s relation=%2d hits=%d kills=%d\n", m.classname, m.relation, m.hits, m.kills);
			if (m.mustSurvive) friendHits += m.hits;
			else hostileKills += m.kills;
		}
		printf("[harness] monster attacks on players=%d, IRelationship calls=%d, Classify calls=%d, gamedata loads=%d\n",
			g_monsterAttacks, g_irelationshipCalls, g_classifyCalls, g_fakeConfigManager.m_loads);

		printf("[harness] model box reads=%d\n", g_modelPtrCalls);
		pass = hostileKills > 0 && friendHits == 0 && g_modelPtrCalls > 0;
		if (g_amxxMode)
			pass = pass && g_irelationshipCalls > 0 && g_fakeConfigManager.m_loads == 1 && g_fakeConfigManager.m_closes == 1;
		else
			pass = pass && g_irelationshipCalls == 0 && g_classifyCalls == 0;	// Metamod only: no virtual calls
	}
	if (g_elevatorMode)
	{
		printf("[harness] lift: rides up=%d (stepped onto the mezzanine %d), rides down=%d, button presses=%d (calls from the top %d), blocked=%d\n",
			g_liftRidesUp, g_liftArrivals, g_liftRidesDown, g_liftPresses, g_liftCalls, g_liftBlocked);

		// a lone bot calls the lift from the top, rides it down and up again
		// (pressing the button on the lift) and gets off at the top
		pass = totalMoved > 1000 && g_liftCalls > 0 && g_liftRidesDown > 0 && g_liftRidesUp >= 2 && g_liftArrivals >= 2;
	}
	if (g_doorsMode)
	{
		bool sorted = g_serverLog.find("Found 3 door(s) on 'harness_box': 1 sealed (") != std::string::npos
			&& g_serverLog.find("1 button-opened, 0 use-only, 1 other.") != std::string::npos;
		bool cutOff = g_serverLog.find("area(s) cut off") != std::string::npos && g_serverLog.find(" 0 area(s) cut off") == std::string::npos
			&& g_serverLog.find("(0 nav link(s) blocked") == std::string::npos;
		bool unblocked = g_serverLog.find("Sealed door 'secret_door' moved") != std::string::npos;
		printf("[harness] doors: sorted right=%s, links blocked and room cut off=%s, unblocked once opened=%s\n",
			sorted ? "yes" : "no", cutOff ? "yes" : "no", unblocked ? "yes" : "no");
		printf("[harness] doors: bot time against the shut door=%.1fs, in the room while shut=%.1fs, once open=%.1fs\n",
			g_doorStallTime, g_roomTimeShut, g_roomTimeOpen);

		// bots leave the shut door alone, and go in once it opens
		pass = pass && sorted && cutOff && unblocked && g_doorStallTime < 1.0f && g_roomTimeShut == 0.0f && g_roomTimeOpen > 0.0f;
	}
	if (g_useDoorsMode)
	{
		bool sorted = g_serverLog.find("Found 3 door(s) on 'harness_box': 0 sealed (0 nav link(s) blocked, 0 area(s) cut off), 2 button-opened, 1 use-only, 0 other.") != std::string::npos;
		printf("[harness] doors: sorted right=%s, +use on nothing=%d\n", sorted ? "yes" : "no", g_doorDenied);
		for (const OpenDoor &d : g_openDoors)
			printf("[harness] door '%s': opened %d time(s), bot time in its room=%.1fs, against it while shut=%.1fs\n", d.name, d.opened, d.roomTime, d.stallTime);

		// bots open the first two and go in, and don't look for the far button
		const OpenDoor &use = g_openDoors[0], &seen = g_openDoors[1], &farAway = g_openDoors[2];
		pass = totalMoved > 1000 && sorted && use.opened > 0 && use.roomTime > 0.0f && seen.opened > 0 && seen.roomTime > 0.0f;
		pass = pass && farAway.opened == 0 && farAway.roomTime == 0.0f && farAway.stallTime < 2.0f;
	}
	if (g_longJumpMode)
	{
		printf("[harness] long jumps=%d (with a visible enemy %d: left %d, right %d, towards it %d, switched side %d)\n",
			g_longJumps, g_ljCombat, g_ljCombatLeft, g_ljCombatRight, g_ljCombatToward, g_ljCombatAlternate);
		printf("[harness] long jumps into a wall=%d, into the pit=%d (walked into the pit %d), without the long jump animation=%d\n", g_ljCrashes, g_ljPitFalls, g_walkPitFalls, g_ljNoLeap);

		// plenty of jumps, in fights to both sides, mostly towards the enemy,
		// and never into a wall or the pit
		pass = pass && g_longJumps >= 30 && g_ljCombat >= 10 && g_longJumps - g_ljCombat >= 5;
		pass = pass && g_ljCombatLeft > 0 && g_ljCombatRight > 0 && g_ljCombatToward * 2 > g_ljCombat;
		pass = pass && g_ljCrashes == 0 && g_ljPitFalls == 0 && g_ljNoLeap == 0;
	}
	printf("[harness] RESULT: %s\n", pass ? "PASS" : "FAIL");
	return pass ? 0 : 3;
}
