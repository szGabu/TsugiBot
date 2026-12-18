// plugin.cpp - Metamod-P and AMX Mod X entry points and hooks for TsugiBot.
//
// One binary, two ways to load it:
//
//  * As a Metamod plugin (addons/metamod/plugins.ini). The bot AI never
//    touches the game DLL's classes: everything it needs is read from
//    edicts, user messages, sounds and events, so it runs next to any
//    Half-Life game DLL.
//
//  * As an AMX Mod X module (addons/amxmodx/configs/modules.ini). AMXX sees
//    our Meta_* exports and loads us through Metamod as well, then calls
//    AMXX_Attach. Only in this mode do we read AMXX's gamedata and call
//    monsters' IRelationship() through its vtable (see monster_awareness.h).
//
// If both happen at once (two copies, or the same file listed in both
// places), the first copy to attach runs the bots and every later one stays
// idle. The claim is a process-wide environment variable, because two
// copies of the library don't share their globals.

#include "tsugibot_common.h"
#include "nav/nav_all.h"
#include "bot/tsugibot.h"
#include "bot/tsugibot_manager.h"
#include "amxx/amxx_api.h"

// ---------------------------------------------------------------------------
// Engine and Metamod globals
// ---------------------------------------------------------------------------
enginefuncs_t g_engfuncs;
globalvars_t *gpGlobals;

meta_globals_t  *gpMetaGlobals;
gamedll_funcs_t *gpGamedllFuncs;
mutil_funcs_t   *gpMetaUtilFuncs;

plugin_info_t Plugin_info = {
	META_INTERFACE_VERSION,	// ifvers
	"TsugiBot",				// name
	TSUGIBOT_VERSION,			// version
	__DATE__,				// date
	"TsugiBot",				// author
	"",						// url
	"TSUGIBOT",				// logtag
	PT_STARTUP,				// loadable: needs to precache and see the map start
	PT_ANYPAUSE,			// unloadable
};

static void PrecacheResources()
{
	g_iBeamSprite = PRECACHE_MODEL("sprites/laserbeam.spr");

	// nav editor feedback
	static const char *const s_sounds[] =
	{
		"buttons/blip1.wav",
		"buttons/blip2.wav",
		"buttons/bell1.wav",
		"buttons/button10.wav",
		"buttons/button11.wav",
		"buttons/lightswitch2.wav",
		"buttons/latchunlocked2.wav",
	};

	for (const char *sound : s_sounds)
		PRECACHE_SOUND((char *)sound);
}

// ---------------------------------------------------------------------------
// Game DLL hooks
// ---------------------------------------------------------------------------
static int DLL_Spawn(edict_t *pent)
{
	// the world spawns first: perfect time to precache
	if (pent && FStrEq(STRING(pent->v.classname), "worldspawn"))
	{
		PrecacheResources();
		TheLifts.OnMapStart();
		TheDoors.OnMapStart();
	}

	RETURN_META_VALUE(MRES_IGNORED, 0);
}

// Lifts need key values the game keeps to itself (a door's lip, a plat's
// height), and doors need every name the map fires to tell which never open
static void DLL_KeyValue(edict_t *pentKeyvalue, KeyValueData *pkvd)
{
	if (pkvd)
	{
		TheLifts.OnKeyValue(pentKeyvalue, pkvd->szClassName, pkvd->szKeyName, pkvd->szValue);
		TheDoors.OnKeyValue(pentKeyvalue, pkvd->szClassName, pkvd->szKeyName, pkvd->szValue);
	}

	RETURN_META(MRES_IGNORED);
}

static void DLL_Touch(edict_t *pentTouched, edict_t *pentOther)
{
	if (g_pTsugiBotManager && pentTouched && (pentTouched->v.flags & FL_FAKECLIENT))
		g_pTsugiBotManager->OnTouch(pentTouched, pentOther);

	RETURN_META(MRES_IGNORED);
}

static void DLL_ClientDisconnect(edict_t *pEntity)
{
	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ClientDisconnect(pEntity);

	RETURN_META(MRES_IGNORED);
}

static void DLL_ServerDeactivate()
{
	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ServerDeactivate();

	RETURN_META(MRES_IGNORED);
}

static void DLL_StartFrame()
{
	Bot_SyncCVars();

	if (g_pTsugiBotManager)
		g_pTsugiBotManager->StartFrame();

	RETURN_META(MRES_IGNORED);
}

static DLL_FUNCTIONS gDllFunctionTable;

C_DLLEXPORT int GetEntityAPI2(DLL_FUNCTIONS *pFunctionTable, int *interfaceVersion)
{
	if (!pFunctionTable || *interfaceVersion != INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gDllFunctionTable, 0, sizeof(gDllFunctionTable));
	gDllFunctionTable.pfnSpawn = DLL_Spawn;
	gDllFunctionTable.pfnTouch = DLL_Touch;
	gDllFunctionTable.pfnKeyValue = DLL_KeyValue;
	gDllFunctionTable.pfnClientDisconnect = DLL_ClientDisconnect;
	gDllFunctionTable.pfnServerDeactivate = DLL_ServerDeactivate;
	gDllFunctionTable.pfnStartFrame = DLL_StartFrame;

	memcpy(pFunctionTable, &gDllFunctionTable, sizeof(DLL_FUNCTIONS));
	return TRUE;
}

// Post hooks: run after the game DLL has done its part
static void DLL_ServerActivate_Post(edict_t *pEdictList, int edictCount, int clientMax)
{
	BotMessages_LookupIds();

	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ServerActivate();

	RETURN_META(MRES_IGNORED);
}

static void DLL_ClientPutInServer_Post(edict_t *pEntity)
{
	if (g_pTsugiBotManager)
		g_pTsugiBotManager->ClientPutInServer(pEntity);

	RETURN_META(MRES_IGNORED);
}

static DLL_FUNCTIONS gDllFunctionTable_Post;

C_DLLEXPORT int GetEntityAPI2_Post(DLL_FUNCTIONS *pFunctionTable, int *interfaceVersion)
{
	if (!pFunctionTable || *interfaceVersion != INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gDllFunctionTable_Post, 0, sizeof(gDllFunctionTable_Post));
	gDllFunctionTable_Post.pfnServerActivate = DLL_ServerActivate_Post;
	gDllFunctionTable_Post.pfnClientPutInServer = DLL_ClientPutInServer_Post;

	memcpy(pFunctionTable, &gDllFunctionTable_Post, sizeof(DLL_FUNCTIONS));
	return TRUE;
}

// ---------------------------------------------------------------------------
// Engine hooks
// ---------------------------------------------------------------------------

// user messages: weapon inventory, ammo and kills
static void Eng_MessageBegin(int msg_dest, int msg_type, const float *pOrigin, edict_t *ed)
{
	BotMessages_Begin(msg_dest, msg_type, pOrigin, ed);
	RETURN_META(MRES_IGNORED);
}

static void Eng_MessageEnd()
{
	BotMessages_End();
	RETURN_META(MRES_IGNORED);
}

static void Eng_WriteByte(int iValue)     { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteChar(int iValue)     { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteShort(int iValue)    { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteLong(int iValue)     { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteAngle(float flValue) { BotMessages_WriteFloat(flValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteCoord(float flValue) { BotMessages_WriteFloat(flValue); RETURN_META(MRES_IGNORED); }
static void Eng_WriteEntity(int iValue)   { BotMessages_WriteInt(iValue); RETURN_META(MRES_IGNORED); }

static void Eng_WriteString(const char *sz)
{
	BotMessages_WriteString(sz);
	RETURN_META(MRES_IGNORED);
}

// sounds: footsteps are synthesized from movement, everything else is heard here
static void Eng_EmitSound(edict_t *entity, int channel, const char *sample, float volume, float attenuation, int fFlags, int pitch)
{
	if (g_pTsugiBotManager && entity && sample)
		g_pTsugiBotManager->OnEmitSound(entity, sample, volume);

	RETURN_META(MRES_IGNORED);
}

// client side weapon events (HL25 style weapons fire through these)
static void Eng_PlaybackEvent(int flags, const edict_t *pInvoker, unsigned short eventindex, float delay,
	float *origin, float *angles, float fparam1, float fparam2, int iparam1, int iparam2, int bparam1, int bparam2)
{
	if (g_pTsugiBotManager && pInvoker)
		g_pTsugiBotManager->OnPlaybackEvent(const_cast<edict_t *>(pInvoker));

	RETURN_META(MRES_IGNORED);
}

// bots issue client commands ("weapon_shotgun") through the game DLL: answer
// the argument queries for them while such a command runs
static const char *Eng_Cmd_Args()
{
	if (IsFakeClientCommandRunning())
		RETURN_META_VALUE(MRES_SUPERCEDE, FakeCmd_Args());

	RETURN_META_VALUE(MRES_IGNORED, nullptr);
}

static const char *Eng_Cmd_Argv(int argc)
{
	if (IsFakeClientCommandRunning())
		RETURN_META_VALUE(MRES_SUPERCEDE, FakeCmd_Argv(argc));

	RETURN_META_VALUE(MRES_IGNORED, nullptr);
}

static int Eng_Cmd_Argc()
{
	if (IsFakeClientCommandRunning())
		RETURN_META_VALUE(MRES_SUPERCEDE, FakeCmd_Argc());

	RETURN_META_VALUE(MRES_IGNORED, 0);
}

static enginefuncs_t gEngineFunctionTable;

C_DLLEXPORT int GetEngineFunctions(enginefuncs_t *pengfuncsFromEngine, int *interfaceVersion)
{
	if (!pengfuncsFromEngine || *interfaceVersion != ENGINE_INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = ENGINE_INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gEngineFunctionTable, 0, sizeof(gEngineFunctionTable));
	gEngineFunctionTable.pfnMessageBegin = Eng_MessageBegin;
	gEngineFunctionTable.pfnMessageEnd = Eng_MessageEnd;
	gEngineFunctionTable.pfnWriteByte = Eng_WriteByte;
	gEngineFunctionTable.pfnWriteChar = Eng_WriteChar;
	gEngineFunctionTable.pfnWriteShort = Eng_WriteShort;
	gEngineFunctionTable.pfnWriteLong = Eng_WriteLong;
	gEngineFunctionTable.pfnWriteAngle = Eng_WriteAngle;
	gEngineFunctionTable.pfnWriteCoord = Eng_WriteCoord;
	gEngineFunctionTable.pfnWriteString = Eng_WriteString;
	gEngineFunctionTable.pfnWriteEntity = Eng_WriteEntity;
	gEngineFunctionTable.pfnEmitSound = Eng_EmitSound;
	gEngineFunctionTable.pfnPlaybackEvent = Eng_PlaybackEvent;
	gEngineFunctionTable.pfnCmd_Args = Eng_Cmd_Args;
	gEngineFunctionTable.pfnCmd_Argv = Eng_Cmd_Argv;
	gEngineFunctionTable.pfnCmd_Argc = Eng_Cmd_Argc;

	memcpy(pengfuncsFromEngine, &gEngineFunctionTable, sizeof(enginefuncs_t));
	return TRUE;
}

// learn user message ids as the game DLL registers them
static int Eng_RegUserMsg_Post(const char *pszName, int iSize)
{
	BotMessages_OnRegUserMsg(pszName, META_RESULT_ORIG_RET(int));
	RETURN_META_VALUE(MRES_IGNORED, 0);
}

static enginefuncs_t gEngineFunctionTable_Post;

C_DLLEXPORT int GetEngineFunctions_Post(enginefuncs_t *pengfuncsFromEngine, int *interfaceVersion)
{
	if (!pengfuncsFromEngine || *interfaceVersion != ENGINE_INTERFACE_VERSION)
	{
		if (interfaceVersion)
			*interfaceVersion = ENGINE_INTERFACE_VERSION;

		return FALSE;
	}

	memset(&gEngineFunctionTable_Post, 0, sizeof(gEngineFunctionTable_Post));
	gEngineFunctionTable_Post.pfnRegUserMsg = Eng_RegUserMsg_Post;

	memcpy(pengfuncsFromEngine, &gEngineFunctionTable_Post, sizeof(enginefuncs_t));
	return TRUE;
}

static META_FUNCTIONS gMetaFunctionTable = {
	nullptr,					// pfnGetEntityAPI
	nullptr,					// pfnGetEntityAPI_Post
	GetEntityAPI2,				// pfnGetEntityAPI2
	GetEntityAPI2_Post,			// pfnGetEntityAPI2_Post
	nullptr,					// pfnGetNewDLLFunctions
	nullptr,					// pfnGetNewDLLFunctions_Post
	GetEngineFunctions,			// pfnGetEngineFunctions
	GetEngineFunctions_Post,	// pfnGetEngineFunctions_Post
};

// ---------------------------------------------------------------------------
// One running copy per process
// ---------------------------------------------------------------------------
static const char *const INSTANCE_ENV = "TSUGIBOT_RUNNING_INSTANCE";

static bool g_bRunning = false;			// this copy runs the bots
static bool g_bAmxxQueried = false;		// AMX Mod X is loading this copy as a module
static bool g_bAmxxAttached = false;	// ... and attached it
static int g_idleAttaches = 0;			// extra Metamod attaches of this same copy
static char g_instanceMarker;			// its address tells copies apart

static void GetInstanceId(char *buffer, size_t size)
{
	Q_snprintf(buffer, size, "%p", static_cast<void *>(&g_instanceMarker));
}

static bool ReadInstanceEnv(char *buffer, size_t size)
{
#ifdef _WIN32
	DWORD len = GetEnvironmentVariableA(INSTANCE_ENV, buffer, (DWORD)size);
	return len > 0 && len < size;
#else
	const char *value = getenv(INSTANCE_ENV);
	if (!value || !value[0])
		return false;

	Q_strlcpy(buffer, value, size);
	return true;
#endif
}

static void WriteInstanceEnv(const char *value)
{
#ifdef _WIN32
	SetEnvironmentVariableA(INSTANCE_ENV, value);
#else
	if (value)
		setenv(INSTANCE_ENV, value, 1);
	else
		unsetenv(INSTANCE_ENV);
#endif
}

// true if this copy may run the bots (no other copy has claimed the process)
static bool ClaimProcess()
{
	char mine[32], owner[64];
	GetInstanceId(mine, sizeof(mine));

	if (ReadInstanceEnv(owner, sizeof(owner)))
		return !Q_strcmp(owner, mine);

	WriteInstanceEnv(mine);
	return true;
}

static void ReleaseProcess()
{
	char mine[32], owner[64];
	GetInstanceId(mine, sizeof(mine));

	if (ReadInstanceEnv(owner, sizeof(owner)) && !Q_strcmp(owner, mine))
		WriteInstanceEnv(nullptr);
}

const char *Plugin_LoadModeName()
{
	if (g_bAmxxAttached)
		return "AMX Mod X module";

	if (g_bAmxxQueried)
		return "AMX Mod X module (not attached yet)";

	return "Metamod plugin";
}

// ---------------------------------------------------------------------------
// Metamod entry points
// ---------------------------------------------------------------------------
C_DLLEXPORT FORCE_STACK_ALIGN void WINAPI GiveFnptrsToDll(enginefuncs_t *pengfuncsFromEngine, globalvars_t *pGlobals)
{
	memcpy(&g_engfuncs, pengfuncsFromEngine, sizeof(enginefuncs_t));
	gpGlobals = pGlobals;
}

C_DLLEXPORT FORCE_STACK_ALIGN int Meta_Query(char * /*ifvers*/, plugin_info_t **pPlugInfo, mutil_funcs_t *pMetaUtilFuncs)
{
	*pPlugInfo = &Plugin_info;
	gpMetaUtilFuncs = pMetaUtilFuncs;
	return TRUE;
}

C_DLLEXPORT FORCE_STACK_ALIGN int Meta_Attach(PLUG_LOADTIME now, META_FUNCTIONS *pFunctionTable, meta_globals_t *pMGlobals, gamedll_funcs_t *pGamedllFuncs)
{
	if (!pMGlobals || !pFunctionTable)
		return FALSE;

	gpMetaGlobals = pMGlobals;
	gpGamedllFuncs = pGamedllFuncs;

	if (g_bRunning || !ClaimProcess())
	{
		// another copy runs the bots: hook nothing, register nothing
		if (g_bRunning)
			g_idleAttaches++;

		memset(pFunctionTable, 0, sizeof(META_FUNCTIONS));
		SERVER_PRINT("[TSUGIBOT] TsugiBot is already running from another load; this copy stays idle.\n");
		return TRUE;
	}

	memcpy(pFunctionTable, &gMetaFunctionTable, sizeof(META_FUNCTIONS));
	g_bRunning = true;

	Bot_RegisterCVars();

	if (!g_pTsugiBotManager)
		g_pTsugiBotManager = new CTsugiBotManager;

	g_pTsugiBotManager->RegisterServerCommands();

	SERVER_PRINT(g_bAmxxQueried ?
		"[TSUGIBOT] TsugiBot " TSUGIBOT_VERSION " loaded as an AMX Mod X module. Type \"tsugibot_about\" for help.\n" :
		"[TSUGIBOT] TsugiBot " TSUGIBOT_VERSION " loaded. Type \"tsugibot_about\" for help.\n");
	return TRUE;
}

C_DLLEXPORT FORCE_STACK_ALIGN int Meta_Detach(PLUG_LOADTIME now, PL_UNLOAD_REASON reason)
{
	if (!g_bRunning)
		return TRUE;

	// this copy was attached twice: the idle attach goes first
	if (g_idleAttaches > 0)
	{
		g_idleAttaches--;
		return TRUE;
	}

	if (g_pTsugiBotManager)
	{
		// kick our fake clients: nothing would drive them anymore
		for (int i = 1; i <= gpGlobals->maxClients; i++)
		{
			CTsugiBot *pBot = g_pTsugiBotManager->GetBotByIndex(i);
			if (pBot)
				g_pTsugiBotManager->KickBot(pBot);
		}

		g_pTsugiBotManager->ServerDeactivate();

		delete g_pTsugiBotManager;
		g_pTsugiBotManager = nullptr;
	}

	Monsters_DisableGameRelationship();
	g_bRunning = false;
	ReleaseProcess();
	return TRUE;
}

// ---------------------------------------------------------------------------
// AMX Mod X module entry points
//
// AMXX calls AMXX_Query, then (because we export Meta_Attach) loads us
// through Metamod, which runs Meta_Query/Meta_Attach, then AMXX_Attach.
// ---------------------------------------------------------------------------
static amxx_module_info_s g_AmxxModuleInfo =
{
	"TsugiBot",				// name
	"TsugiBot",				// author
	TSUGIBOT_VERSION,		// version
	0,						// reload: no, we live as long as Metamod keeps us
	TSUGIBOT_LOGTAG,		// logtag
	"tsugibot",				// library
	"",						// libclass
};

static PFN_PRINT_SRVCONSOLE g_pfnAmxxPrint = nullptr;

C_DLLEXPORT int AMXX_Query(int *interfaceVersion, amxx_module_info_s *moduleInfo)
{
	if (!interfaceVersion || !moduleInfo)
		return AMXX_PARAM;

	if (*interfaceVersion != AMXX_INTERFACE_VERSION)
	{
		*interfaceVersion = AMXX_INTERFACE_VERSION;
		return AMXX_IFVERS;
	}

	memcpy(moduleInfo, &g_AmxxModuleInfo, sizeof(amxx_module_info_s));
	g_bAmxxQueried = true;
	return AMXX_OK;
}

// Read the vtable slots of IRelationship and Classify from AMXX's
// "common.games" gamedata (the same data Ham Sandwich uses)
static void LoadMonsterRelationshipOffsets(PFN_REQ_FNPTR reqFnptr)
{
	PFN_GET_CONFIG_MANAGER pfnGetConfigManager = (PFN_GET_CONFIG_MANAGER)reqFnptr("GetConfigManager");
	IGameConfigManager *pManager = pfnGetConfigManager ? pfnGetConfigManager() : nullptr;

	if (!pManager)
	{
		g_pfnAmxxPrint("[TSUGIBOT] AMX Mod X has no game config manager; monsters use the safe logic.\n");
		return;
	}

	IGameConfig *pConfig = nullptr;
	char error[256] = "";

	if (!pManager->LoadGameConfigFile("common.games", &pConfig, error, sizeof(error)) || !pConfig)
	{
		g_pfnAmxxPrint("[TSUGIBOT] Couldn't read the common.games gamedata (%s); monsters use the safe logic.\n", error);
		return;
	}

	TypeDescription value;
	int base = 0, irelationship = -1, classify = -1;

	if (pConfig->GetOffset("base", &value))
		base = value.fieldOffset;

	if (pConfig->GetOffset("irelationship", &value) && value.fieldOffset >= 0)
		irelationship = value.fieldOffset;

	if (pConfig->GetOffset("classify", &value) && value.fieldOffset >= 0)
		classify = value.fieldOffset;

	pManager->CloseGameConfigFile(pConfig);

	if (irelationship < 0 && classify < 0)
	{
		g_pfnAmxxPrint("[TSUGIBOT] The gamedata doesn't cover this mod; monsters use the safe logic.\n");
		return;
	}

	Monsters_EnableGameRelationship(base, irelationship, classify);
	g_pfnAmxxPrint("[TSUGIBOT] Monster relationships come from %s.\n", Monsters_RelationshipSource());
}

static void AmxxPrintFallback(const char *format, ...)
{
}

C_DLLEXPORT int AMXX_Attach(PFN_REQ_FNPTR reqFnptr)
{
	if (!reqFnptr)
		return AMXX_PARAM;

	g_pfnAmxxPrint = (PFN_PRINT_SRVCONSOLE)reqFnptr("PrintSrvConsole");
	if (!g_pfnAmxxPrint)
		g_pfnAmxxPrint = AmxxPrintFallback;

	if (!g_bRunning)
	{
		// another copy (a Metamod plugin, or another module file) runs the bots
		g_pfnAmxxPrint("[TSUGIBOT] TsugiBot is already running from another load; this module stays idle.\n");
		return AMXX_OK;
	}

	g_bAmxxAttached = true;
	LoadMonsterRelationshipOffsets(reqFnptr);
	return AMXX_OK;
}

C_DLLEXPORT int AMXX_Detach()
{
	if (g_bAmxxAttached)
		Monsters_DisableGameRelationship();

	g_bAmxxAttached = false;
	g_bAmxxQueried = false;
	return AMXX_OK;
}
