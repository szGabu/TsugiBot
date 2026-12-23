// tsugibot.h - common header for every TsugiBot translation unit.
//
// Pulls in the HL25 SDK (engine API) and Metamod-P headers, plus a thin
// compatibility layer so code ported from ReGameDLL_CS (Q_* helpers,
// CONSOLE_ECHO, UTIL_* trace helpers, ...) compiles inside a Metamod plugin,
// where no game-DLL classes (CBaseEntity, CBasePlayer) are available.
//
// Every entity outside the bot itself is handled through edict_t.

#ifndef TSUGIBOT_COMMON_H
#define TSUGIBOT_COMMON_H

// STL first: the SDK defines min/max macros on Linux.
#include <list>
#include <vector>
#include <algorithm>
#include <new>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>

// Our Vector must win over the SDK one (same include guard).
#include "vector.h"

#include <extdll.h>
#include <meta_api.h>
#include <usercmd.h>

#ifndef MAX_CLIENTS
#define MAX_CLIENTS 32
#endif
#ifndef Assert
#define Assert(x) ((void)0)
#endif

#ifndef PITCH
#define PITCH 0
#define YAW   1
#define ROLL  2
#endif

// spectator modes (pev->iuser1)
#ifndef OBS_NONE
#define OBS_NONE         0
#define OBS_CHASE_LOCKED 1
#define OBS_CHASE_FREE   2
#define OBS_ROAMING      3
#define OBS_IN_EYE       4
#define OBS_MAP_FREE     5
#define OBS_MAP_CHASE    6
#endif

#ifndef BIT
#define BIT(n) (1 << (n))
#endif

#ifdef min
#undef min
#endif
#ifdef max
#undef max
#endif

#ifdef _WIN32
#define strcasecmp  _stricmp
#define strncasecmp _strnicmp
#endif

// The ReGameDLL code is ported with its bug fixes enabled.
#define REGAMEDLL_FIXES
#define REGAMEDLL_ADD

#define DbgAssert(x) ((void)0)
#define NOXREF

#define TSUGIBOT_VERSION "0.5.0"
#define TSUGIBOT_LOGTAG  "TSUGIBOT"

// ---------------------------------------------------------------------------
// Q_* helpers used throughout the ReGameDLL bot code
// ---------------------------------------------------------------------------
template <typename T> inline T Q_min(T a, T b) { return (a < b) ? a : b; }
template <typename T> inline T Q_max(T a, T b) { return (a > b) ? a : b; }
template <typename T> inline T Q_clamp(T a, T lo, T hi) { return (a < lo) ? lo : ((a > hi) ? hi : a); }
inline float Q_abs(float a) { return (a < 0.0f) ? -a : a; }
inline int Q_abs(int a) { return (a < 0) ? -a : a; }
inline float Q_fabs(float a) { return fabsf(a); }
inline float Q_sqrt(float a) { return sqrtf(a); }
inline float Q_sin(float a) { return sinf(a); }
inline float Q_cos(float a) { return cosf(a); }
inline float Q_atan(float a) { return atanf(a); }
inline float Q_atan2(float a, float b) { return atan2f(a, b); }
inline float Q_acos(float a) { return acosf(a); }
inline float Q_floor(float a) { return floorf(a); }
inline float Q_rad2deg(float a) { return a * (180.0f / (float)M_PI); }
inline float Q_deg2rad(float a) { return a * ((float)M_PI / 180.0f); }

#define Q_strlen   strlen
#define Q_strcmp   strcmp
#define Q_strncmp  strncmp
#define Q_stricmp  strcasecmp
#define Q_strnicmp strncasecmp
#define Q_strcpy   strcpy
#define Q_strncpy  strncpy
#define Q_strcat   strcat
#define Q_strchr   strchr
#define Q_strrchr  strrchr
#define Q_strstr   strstr
#define Q_snprintf snprintf
#define Q_vsnprintf vsnprintf
#define Q_sprintf  sprintf
#define Q_atoi     atoi
#define Q_atof     atof
#define Q_memset   memset
#define Q_memcpy   memcpy
#define Q_memmove  memmove
#define Q_fprintf  fprintf

// Always NUL-terminates.
inline char *Q_strlcpy(char *dst, const char *src, size_t size)
{
	if (size == 0)
		return dst;
	size_t len = strlen(src);
	if (len >= size)
		len = size - 1;
	memcpy(dst, src, len);
	dst[len] = '\0';
	return dst;
}
template <size_t N> inline char *Q_strlcpy(char (&dst)[N], const char *src) { return Q_strlcpy(dst, src, N); }

#ifndef ARRAYSIZE
#define ARRAYSIZE(p) (sizeof(p) / sizeof(p[0]))
#endif

typedef unsigned char byte;

// ---------------------------------------------------------------------------
// Engine / Metamod globals (defined in plugin.cpp)
// ---------------------------------------------------------------------------
extern enginefuncs_t g_engfuncs;
extern globalvars_t *gpGlobals;
extern meta_globals_t *gpMetaGlobals;
extern gamedll_funcs_t *gpGamedllFuncs;
extern mutil_funcs_t *gpMetaUtilFuncs;
extern plugin_info_t Plugin_info;

// how this copy was loaded: "Metamod plugin", "AMX Mod X module", ...
const char *Plugin_LoadModeName();

// ---------------------------------------------------------------------------
// Console output
// ---------------------------------------------------------------------------
void CONSOLE_ECHO(const char *pszMsg, ...);
void CONSOLE_ECHO_LOGGED(const char *pszMsg, ...);
char *SharedVarArgs(const char *format, ...);

// ---------------------------------------------------------------------------
// Player / entity helpers (replacements for CBaseEntity / CBasePlayer members)
// ---------------------------------------------------------------------------
inline bool IsValidEdict(const edict_t *pEdict)
{
	return pEdict && !pEdict->free && (*g_engfuncs.pfnEntOffsetOfPEntity)(pEdict) != 0;
}

edict_t *UTIL_PlayerEdictByIndex(int playerIndex);   // NULL if not a connected client
bool IsPlayerConnected(const edict_t *pPlayer);       // connected, has a name
bool IsPlayerAlive(const edict_t *pPlayer);            // connected and alive
bool IsPlayerBot(const edict_t *pPlayer);              // fake client
bool IsPlayerSpectator(const edict_t *pPlayer);        // HLTV / observer
inline Vector EyePosition(const edict_t *pEdict) { return pEdict->v.origin + pEdict->v.view_ofs; }
inline Vector BodyCenter(const edict_t *pEdict) { return (pEdict->v.absmin + pEdict->v.absmax) * 0.5f; }
int GetPlayerTeam(const edict_t *pPlayer);             // 0 == no team (free for all)
bool ArePlayersTeammates(const edict_t *a, const edict_t *b);
const char *GetPlayerName(const edict_t *pPlayer);
inline bool UTIL_IsValidPlayer(const edict_t *pPlayer) { return IsPlayerConnected(pPlayer); }

edict_t *UTIL_FindEdictByClassname(edict_t *pStart, const char *szName);
edict_t *UTIL_FindEdictInSphere(edict_t *pStart, const Vector &vecCenter, float flRadius);
edict_t *UTIL_GetLocalPlayer();                        // listen server host, or NULL
Vector UTIL_ComputeOrigin(edict_t *pentEdict);         // origin, or bmodel center

void UTIL_DrawBeamPoints(Vector vecStart, Vector vecEnd, int iLifetime, byte bRed, byte bGreen, byte bBlue);
void UTIL_DrawBox(struct Extent *extent, int lifetime, int red, int green, int blue);
void UTIL_SayTextAll(const char *pText);
void UTIL_HudMessageAll(const char *pText);
void UTIL_ShowProgressText(const char *pText);

// Sprite used for debug beams; precached by the plugin on map start.
extern int g_iBeamSprite;

// Sound emitted by the bot plugin itself (nav editor feedback).
void TSUGIBOT_PlaySound(edict_t *pEntity, const char *sample);

// ---------------------------------------------------------------------------
// Low level file output (nav file saving)
// ---------------------------------------------------------------------------
#include <fcntl.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <io.h>
#else
#include <unistd.h>
inline int _write(int fd, const void *buf, unsigned int count) { return (int)write(fd, buf, count); }
inline int _close(int fd) { return close(fd); }
#endif

#define GET_FILE_SIZE (*g_engfuncs.pfnGetFileSize)

inline void Q_FixSlashes(char *pname)
{
	for (; *pname; pname++)
	{
#ifdef _WIN32
		if (*pname == '/')
			*pname = '\\';
#else
		if (*pname == '\\')
			*pname = '/';
#endif
	}
}

// ---------------------------------------------------------------------------
// Console variables (registered as "tsugibot_*", see tsugibot_init.cpp)
// ---------------------------------------------------------------------------
void Bot_RegisterCVars();
void Bot_SyncCVars();

extern cvar_t cv_bot_traceview;
extern cvar_t cv_bot_stop;
extern cvar_t cv_bot_show_nav;
extern cvar_t cv_bot_show_danger;
extern cvar_t cv_bot_nav_edit;
extern cvar_t cv_bot_nav_zdraw;
extern cvar_t cv_bot_walk;
extern cvar_t cv_bot_difficulty;
extern cvar_t cv_bot_debug;
extern cvar_t cv_bot_quicksave;
extern cvar_t cv_bot_quota;
extern cvar_t cv_bot_quota_mode;
extern cvar_t cv_bot_prefix;
extern cvar_t cv_bot_allow_rogues;
extern cvar_t cv_bot_join_after_player;
extern cvar_t cv_bot_auto_vacate;
extern cvar_t cv_bot_zombie;
extern cvar_t cv_bot_join_delay;
extern cvar_t cv_bot_freeze;
extern cvar_t cv_bot_mimic;
extern cvar_t cv_bot_mimic_yaw_offset;
extern cvar_t cv_bot_auto_generate;
extern cvar_t cv_bot_gamekind;
extern cvar_t cv_bot_longjump;
extern cvar_t cv_bot_gaussjump;
extern cvar_t cv_bot_profile_db;

#endif // TSUGIBOT_COMMON_H
