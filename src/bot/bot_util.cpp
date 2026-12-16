// bot_util.cpp - engine helpers and the compatibility layer.
// Ported from ReGameDLL_CS game_shared/bot/bot_util.cpp; the UTIL_* trace
// helpers normally provided by the game DLL's util.cpp are implemented here
// on top of the engine function table.

#include "tsugibot_common.h"
#include "nav/nav_all.h"

const Vector g_vecZero = Vector(0, 0, 0);
int g_iBeamSprite = 0;

// ---------------------------------------------------------------------------
// Console
// ---------------------------------------------------------------------------
void CONSOLE_ECHO(const char *pszMsg, ...)
{
	va_list argptr;
	static char szStr[1024];

	va_start(argptr, pszMsg);
	vsnprintf(szStr, sizeof(szStr), pszMsg, argptr);
	va_end(argptr);

	SERVER_PRINT(szStr);
}

void CONSOLE_ECHO_LOGGED(const char *pszMsg, ...)
{
	va_list argptr;
	static char szStr[1024];

	va_start(argptr, pszMsg);
	vsnprintf(szStr, sizeof(szStr), pszMsg, argptr);
	va_end(argptr);

	SERVER_PRINT(szStr);
	ALERT(at_logged, "%s", szStr);
}

char *SharedVarArgs(const char *format, ...)
{
	va_list argptr;
	const int BufLen = 1024;
	const int NumBuffers = 4;
	static char string[NumBuffers][BufLen];
	static int curstring = 0;

	curstring = (curstring + 1) % NumBuffers;

	va_start(argptr, format);
	vsnprintf(string[curstring], BufLen, format, argptr);
	va_end(argptr);

	return string[curstring];
}

// ---------------------------------------------------------------------------
// SDK util.h functions (the game DLL normally implements these)
// ---------------------------------------------------------------------------
void UTIL_TraceLine(const Vector &vecStart, const Vector &vecEnd, IGNORE_MONSTERS igmon, IGNORE_GLASS ignoreGlass, edict_t *pentIgnore, TraceResult *ptr)
{
	TRACE_LINE(vecStart, vecEnd, (igmon == ignore_monsters ? TRUE : FALSE) | (ignoreGlass ? 0x100 : 0), pentIgnore, ptr);
}

void UTIL_TraceLine(const Vector &vecStart, const Vector &vecEnd, IGNORE_MONSTERS igmon, edict_t *pentIgnore, TraceResult *ptr)
{
	TRACE_LINE(vecStart, vecEnd, (igmon == ignore_monsters ? TRUE : FALSE), pentIgnore, ptr);
}

void UTIL_TraceHull(const Vector &vecStart, const Vector &vecEnd, IGNORE_MONSTERS igmon, int hullNumber, edict_t *pentIgnore, TraceResult *ptr)
{
	TRACE_HULL(vecStart, vecEnd, (igmon == ignore_monsters ? TRUE : FALSE), hullNumber, pentIgnore, ptr);
}

void UTIL_MakeVectors(const Vector &vecAngles)
{
	MAKE_VECTORS(vecAngles);
}

Vector UTIL_VecToAngles(const Vector &vec)
{
	float rgflVecOut[3];
	VEC_TO_ANGLES(vec, rgflVecOut);
	return Vector(rgflVecOut);
}

void UTIL_SetOrigin(entvars_t *pev, const Vector &vecOrigin)
{
	edict_t *ent = ENT(pev);
	if (ent)
		SET_ORIGIN(ent, vecOrigin);
}

// ---------------------------------------------------------------------------
// Players
// ---------------------------------------------------------------------------
edict_t *UTIL_PlayerEdictByIndex(int playerIndex)
{
	if (playerIndex < 1 || playerIndex > gpGlobals->maxClients)
		return nullptr;

	edict_t *pEdict = INDEXENT(playerIndex);
	if (!IsPlayerConnected(pEdict))
		return nullptr;

	return pEdict;
}

bool IsPlayerConnected(const edict_t *pPlayer)
{
	if (!IsValidEdict(pPlayer))
		return false;

	if (!(pPlayer->v.flags & (FL_CLIENT | FL_FAKECLIENT)))
		return false;

	if (pPlayer->v.netname == 0 || STRING(pPlayer->v.netname)[0] == '\0')
		return false;

	return true;
}

bool IsPlayerSpectator(const edict_t *pPlayer)
{
	if (pPlayer->v.flags & (FL_SPECTATOR | FL_PROXY))
		return true;

	// HL observer mode
	if (pPlayer->v.iuser1 != 0)
		return true;

	return false;
}

bool IsPlayerAlive(const edict_t *pPlayer)
{
	if (!IsPlayerConnected(pPlayer))
		return false;

	if (IsPlayerSpectator(pPlayer))
		return false;

	if (pPlayer->v.deadflag != DEAD_NO || pPlayer->v.health <= 0.0f)
		return false;

	if (pPlayer->v.solid == SOLID_NOT && (pPlayer->v.effects & EF_NODRAW))
		return false;

	return true;
}

bool IsPlayerBot(const edict_t *pPlayer)
{
	return (pPlayer->v.flags & FL_FAKECLIENT) != 0;
}

const char *GetPlayerName(const edict_t *pPlayer)
{
	if (!pPlayer || !pPlayer->v.netname)
		return "";

	return STRING(pPlayer->v.netname);
}

// Team handling for arbitrary HL mods:
//   * mp_teamplay 0 (or missing)   -> everybody is on their own (team 0)
//   * pev->team set by the mod      -> use it
//   * otherwise ("model" teams, as in HLDM teamplay) -> map the team/model
//     key to a small stable number
static int TeamNameToNumber(const char *name)
{
	static char s_teamNames[32][32];
	static int s_teamCount = 0;

	if (!name || !name[0])
		return 0;

	for (int i = 0; i < s_teamCount; i++)
	{
		if (!Q_stricmp(s_teamNames[i], name))
			return i + 1;
	}

	if (s_teamCount >= 32)
		return 0;

	Q_strlcpy(s_teamNames[s_teamCount], name, sizeof(s_teamNames[0]));
	return ++s_teamCount;
}

int GetPlayerTeam(const edict_t *pPlayer)
{
	if (!pPlayer)
		return 0;

	static cvar_t *s_teamplay = nullptr;
	if (!s_teamplay)
		s_teamplay = CVAR_GET_POINTER("mp_teamplay");

	if (!s_teamplay || s_teamplay->value <= 0.0f)
		return 0;

	if (pPlayer->v.team != 0)
		return pPlayer->v.team;

	char *infobuffer = GET_INFOKEYBUFFER(const_cast<edict_t *>(pPlayer));
	const char *team = INFOKEY_VALUE(infobuffer, (char *)"team");
	if (!team || !team[0])
		team = INFOKEY_VALUE(infobuffer, (char *)"model");

	return TeamNameToNumber(team);
}

bool ArePlayersTeammates(const edict_t *a, const edict_t *b)
{
	if (a == b)
		return true;

	int teamA = GetPlayerTeam(a);
	if (teamA == 0)
		return false;

	return teamA == GetPlayerTeam(b);
}

int UTIL_ClientsInGame()
{
	int count = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		if (UTIL_PlayerEdictByIndex(i))
			count++;
	}

	return count;
}

int UTIL_HumansInGame(bool ignoreSpectators)
{
	int count = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || IsPlayerBot(pPlayer))
			continue;

		if (pPlayer->v.flags & FL_PROXY)
			continue;

		if (ignoreSpectators && IsPlayerSpectator(pPlayer))
			continue;

		count++;
	}

	return count;
}

int UTIL_BotsInGame()
{
	int count = 0;
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (pPlayer && IsPlayerBot(pPlayer))
			count++;
	}

	return count;
}

bool UTIL_IsNameTaken(const char *name, bool ignoreHumans)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer)
			continue;

		if (ignoreHumans && !IsPlayerBot(pPlayer))
			continue;

		if (!Q_stricmp(name, GetPlayerName(pPlayer)))
			return true;
	}

	return false;
}

// Return the closest active player to the given position.
// If 'distance' is non-NULL, the distance to the closest player is returned in it.
edict_t *UTIL_GetClosestPlayer(const Vector *pos, float *distance)
{
	edict_t *closePlayer = nullptr;
	float closeDistSq = 1.0e12f;

	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || !IsPlayerAlive(pPlayer))
			continue;

		float distSq = (pPlayer->v.origin - *pos).LengthSquared();
		if (distSq < closeDistSq)
		{
			closeDistSq = distSq;
			closePlayer = pPlayer;
		}
	}

	if (distance)
		*distance = Q_sqrt(closeDistSq);

	return closePlayer;
}

// Return the closest active player on the given team to the given position.
edict_t *UTIL_GetClosestPlayer(const Vector *pos, int team, float *distance)
{
	edict_t *closePlayer = nullptr;
	float closeDistSq = 1.0e12f;

	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || !IsPlayerAlive(pPlayer))
			continue;

		if (GetPlayerTeam(pPlayer) != team)
			continue;

		float distSq = (pPlayer->v.origin - *pos).LengthSquared();
		if (distSq < closeDistSq)
		{
			closeDistSq = distSq;
			closePlayer = pPlayer;
		}
	}

	if (distance)
		*distance = Q_sqrt(closeDistSq);

	return closePlayer;
}

bool UTIL_IsVisibleToTeam(const Vector &spot, int team, float maxRange)
{
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || !IsPlayerAlive(pPlayer))
			continue;

		if (GetPlayerTeam(pPlayer) != team)
			continue;

		if (maxRange > 0.0f && (spot - BodyCenter(pPlayer)).IsLengthGreaterThan(maxRange))
			continue;

		TraceResult result;
		UTIL_TraceLine(EyePosition(pPlayer), spot, ignore_monsters, ignore_glass, pPlayer, &result);

		if (result.flFraction == 1.0f)
			return true;
	}

	return false;
}

// Return the local player (listen server host). Used by the nav editor.
edict_t *UTIL_GetLocalPlayer()
{
	if (IS_DEDICATED_SERVER())
	{
		// on a dedicated server, the first human is the "editor"
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
			if (pPlayer && !IsPlayerBot(pPlayer) && !(pPlayer->v.flags & FL_PROXY))
				return pPlayer;
		}

		return nullptr;
	}

	return UTIL_PlayerEdictByIndex(1);
}

// ---------------------------------------------------------------------------
// Entities
// ---------------------------------------------------------------------------
edict_t *UTIL_FindEdictByClassname(edict_t *pStart, const char *szName)
{
	edict_t *pEdict = FIND_ENTITY_BY_STRING(pStart, "classname", szName);
	if (FNullEnt(pEdict))
		return nullptr;

	return pEdict;
}

edict_t *UTIL_FindEdictInSphere(edict_t *pStart, const Vector &vecCenter, float flRadius)
{
	edict_t *pEdict = FIND_ENTITY_IN_SPHERE(pStart, vecCenter, flRadius);
	if (FNullEnt(pEdict))
		return nullptr;

	return pEdict;
}

Vector UTIL_ComputeOrigin(edict_t *pentEdict)
{
	entvars_t *pevVars = VARS(pentEdict);
	if (pevVars->origin.x == 0.0f && pevVars->origin.y == 0.0f && pevVars->origin.z == 0.0f)
		return (pevVars->absmax + pevVars->absmin) * 0.5f;

	return pevVars->origin;
}

// ---------------------------------------------------------------------------
// Debug drawing and messages
// ---------------------------------------------------------------------------
void UTIL_DrawBeamPoints(Vector vecStart, Vector vecEnd, int iLifetime, byte bRed, byte bGreen, byte bBlue)
{
	if (!g_iBeamSprite)
		return;

	MESSAGE_BEGIN(MSG_PVS, SVC_TEMPENTITY, vecStart);
		WRITE_BYTE(TE_BEAMPOINTS);
		WRITE_COORD(vecStart.x);
		WRITE_COORD(vecStart.y);
		WRITE_COORD(vecStart.z);
		WRITE_COORD(vecEnd.x);
		WRITE_COORD(vecEnd.y);
		WRITE_COORD(vecEnd.z);
		WRITE_SHORT(g_iBeamSprite);
		WRITE_BYTE(0);
		WRITE_BYTE(0);
		WRITE_BYTE(iLifetime);
		WRITE_BYTE(10);
		WRITE_BYTE(0);
		WRITE_BYTE(bRed);
		WRITE_BYTE(bGreen);
		WRITE_BYTE(bBlue);
		WRITE_BYTE(255);
		WRITE_BYTE(0);
	MESSAGE_END();
}

void UTIL_DrawBox(Extent *extent, int lifetime, int red, int green, int blue)
{
	Vector v[8];
	v[0].x = extent->lo.x; v[0].y = extent->lo.y; v[0].z = extent->lo.z;
	v[1].x = extent->hi.x; v[1].y = extent->lo.y; v[1].z = extent->lo.z;
	v[2].x = extent->hi.x; v[2].y = extent->hi.y; v[2].z = extent->lo.z;
	v[3].x = extent->lo.x; v[3].y = extent->hi.y; v[3].z = extent->lo.z;
	v[4].x = extent->lo.x; v[4].y = extent->lo.y; v[4].z = extent->hi.z;
	v[5].x = extent->hi.x; v[5].y = extent->lo.y; v[5].z = extent->hi.z;
	v[6].x = extent->hi.x; v[6].y = extent->hi.y; v[6].z = extent->hi.z;
	v[7].x = extent->lo.x; v[7].y = extent->hi.y; v[7].z = extent->hi.z;

	static int edge[] =
	{
		1, 2, 3, 4, -1,
		5, 6, 7, 8, -5,
		1, -5,
		2, -6,
		3, -7,
		4, -8,
		0	// end iterator
	};

	Vector from, to;
	bool restart = true;

	for (int i = 0; edge[i] != 0; i++)
	{
		if (restart)
		{
			to = v[edge[i] - 1];
			restart = false;
			continue;
		}

		from = to;

		int index = edge[i];
		if (index < 0)
		{
			restart = true;
			index = -index;
		}

		to = v[index - 1];

		UTIL_DrawBeamPoints(from, to, lifetime, red, green, blue);
		UTIL_DrawBeamPoints(to, from, lifetime, red, green, blue);
	}
}

static void HudTextAll(const char *text, int channel, float x, float y, int r, int g, int b, float hold)
{
	// TE_TEXTMESSAGE is handled by the engine's client, so it works in any mod
	for (int i = 1; i <= gpGlobals->maxClients; i++)
	{
		edict_t *pPlayer = UTIL_PlayerEdictByIndex(i);
		if (!pPlayer || IsPlayerBot(pPlayer))
			continue;

		MESSAGE_BEGIN(MSG_ONE_UNRELIABLE, SVC_TEMPENTITY, nullptr, pPlayer);
			WRITE_BYTE(TE_TEXTMESSAGE);
			WRITE_BYTE(channel & 0xFF);
			WRITE_SHORT(FixedSigned16(x, 1 << 13));
			WRITE_SHORT(FixedSigned16(y, 1 << 13));
			WRITE_BYTE(0);           // effect
			WRITE_BYTE(r);
			WRITE_BYTE(g);
			WRITE_BYTE(b);
			WRITE_BYTE(0);
			WRITE_BYTE(255);
			WRITE_BYTE(255);
			WRITE_BYTE(255);
			WRITE_BYTE(0);
			WRITE_SHORT(FixedUnsigned16(0.0f, 1 << 8)); // fade in
			WRITE_SHORT(FixedUnsigned16(0.5f, 1 << 8)); // fade out
			WRITE_SHORT(FixedUnsigned16(hold, 1 << 8));
			WRITE_STRING(text);
		MESSAGE_END();
	}
}

void UTIL_HudMessageAll(const char *pText)
{
	HudTextAll(pText, 1, -1.0f, 0.3f, 100, 255, 100, 5.0f);
}

void UTIL_ShowProgressText(const char *pText)
{
	HudTextAll(pText, 2, -1.0f, 0.15f, 255, 200, 50, 2.0f);
}

void HintMessageToAllPlayers(const char *message)
{
	UTIL_HudMessageAll(message);
}

void UTIL_SayTextAll(const char *pText)
{
	// Mods differ in their chat messages; the HUD text works everywhere.
	HudTextAll(pText, 3, 0.05f, 0.6f, 255, 255, 255, 4.0f);
	CONSOLE_ECHO("%s\n", pText);
}

void TSUGIBOT_PlaySound(edict_t *pEntity, const char *sample)
{
	if (!pEntity)
		return;

	EMIT_SOUND_DYN2(pEntity, CHAN_ITEM, sample, 1.0f, ATTN_NORM, 0, PITCH_NORM);
}

// The Metamod SDK util declares these; provide them for HudTextAll.
short FixedSigned16(float value, float scale)
{
	int output = (int)(value * scale);
	if (output > 32767)
		output = 32767;
	if (output < -32768)
		output = -32768;

	return (short)output;
}

unsigned short FixedUnsigned16(float value, float scale)
{
	int output = (int)(value * scale);
	if (output < 0)
		output = 0;
	if (output > 0xFFFF)
		output = 0xFFFF;

	return (unsigned short)output;
}

// ---------------------------------------------------------------------------
// Trig tables
// ---------------------------------------------------------------------------
#define COS_TABLE_SIZE 256
static float cosTable[COS_TABLE_SIZE];

void InitBotTrig()
{
	for (int i = 0; i < COS_TABLE_SIZE; i++)
	{
		float angle = 2.0f * (float)M_PI * float(i) / float(COS_TABLE_SIZE - 1);
		cosTable[i] = Q_cos(angle);
	}
}

float BotCOS(float angle)
{
	angle = NormalizeAnglePositive(angle);
	int i = angle * ((COS_TABLE_SIZE - 1) / 360.0f);
	return cosTable[i];
}

float BotSIN(float angle)
{
	angle = NormalizeAnglePositive(angle - 90);
	int i = angle * ((COS_TABLE_SIZE - 1) / 360.0f);
	return cosTable[i];
}

// SDK util.cpp functions the AI code uses
float UTIL_VecToYaw(const Vector &vec)
{
	return (*g_engfuncs.pfnVecToYaw)(vec);
}

void EMIT_SOUND_DYN(edict_t *entity, int channel, const char *sample, float volume, float attenuation, int flags, int pitch)
{
	(*g_engfuncs.pfnEmitSound)(entity, channel, sample, volume, attenuation, flags, pitch);
}
